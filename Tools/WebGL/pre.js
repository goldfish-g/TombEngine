// Runs before TombEngine starts in the browser.
//
// Games are made on Windows, where file names don't care about case and paths
// may use backslashes, and games rely on both (a script loading "Data\Title.ten"
// from data/title.ten). The engine's file system is made to behave the same.

Module['preRun'] = Module['preRun'] || [];
Module['preRun'].push(function () {
  var ENOENT = 44;

  var lookupPath = FS.lookupPath;
  FS.lookupPath = function (path, options) {
    if (typeof path === 'string' && path.indexOf('\\') >= 0) {
      path = path.replace(/\\/g, '/');
    }
    return lookupPath(path, options);
  };

  var lookupNode = FS.lookupNode;
  FS.lookupNode = function (parent, name) {
    try {
      return lookupNode(parent, name);
    } catch (error) {
      if (!(error instanceof FS.ErrnoError) || error.errno !== ENOENT || !parent.contents) {
        throw error;
      }
      var wanted = name.toLowerCase();
      for (var key in parent.contents) {
        if (key.toLowerCase() === wanted) {
          return lookupNode(parent, key);
        }
      }
      throw error;
    }
  };
});

// Videos (see Specific/Platform/Web/VideoWeb.cpp), played by the browser's own <video>
// elements: they decode in the browser and play their sound through it, and the
// engine copies their frames into a texture on the GPU. The page can say where a
// video is with Module.tenWebVideoUrl(path), so large videos stream from there;
// otherwise a video found in the engine's file system plays from memory.
// Main thread only, as the elements; the engine calls these through it.
Module['tenWebVideo'] = {
  players: {},

  // Opens the first of the paths found. Returns its index, or -1.
  open: function (id, paths, loop, muted) {
    for (var i = 0; i < paths.length; i++) {
      var url = Module['tenWebVideoUrl'] ? Module['tenWebVideoUrl'](paths[i]) : null;
      var objectUrl = null;
      if (!url) {
        try {
          var data = FS.readFile(paths[i]);
          objectUrl = url = URL.createObjectURL(new Blob([data]));
        } catch (error) {
          continue;
        }
      }

      // In the page but not seen: some browsers don't decode videos outside it.
      var video = document.createElement('video');
      video.playsInline = true;
      video.preload = 'auto';
      video.loop = !!loop;
      video.muted = !!muted;
      video.style.cssText = 'position:fixed;left:0;top:0;width:1px;height:1px;opacity:0;pointer-events:none';
      document.body.appendChild(video);

      var player = { video: video, objectUrl: objectUrl, frames: 0, lastTime: -1, error: false };
      video.addEventListener('error', function () { player.error = true; });
      video.src = url;
      this.players[id] = player;
      this.play(id);
      return i;
    }
    return -1;
  },

  play: function (id) {
    var player = this.players[id];
    if (!player)
      return;

    var started = player.video.play();
    if (started && started.catch) {
      started.catch(function (error) {
        if (error && error.name === 'NotAllowedError' && !player.video.muted) {
          // Not allowed to play with sound yet: play without.
          player.video.muted = true;
          player.video.play().catch(function () { player.error = true; });
        } else if (error && error.name !== 'AbortError') {
          player.error = true;
        }
      });
    }
  },

  pause: function (id) {
    var player = this.players[id];
    if (player)
      player.video.pause();
  },

  seek: function (id, seconds) {
    var player = this.players[id];
    if (player)
      player.video.currentTime = seconds;
  },

  // Writes the frames shown so far, time, duration, width, height and flags
  // (1 ready, 2 playing, 4 paused, 8 ended, 16 failed) as doubles at the address.
  state: function (id, address, volume) {
    var player = this.players[id];
    var values = [0, 0, 0, 0, 0, 16];
    if (player) {
      var video = player.video;
      video.volume = Math.min(Math.max(volume, 0), 1);
      var ready = video.readyState >= 2 && video.videoWidth > 0;
      if (ready && video.currentTime !== player.lastTime) {
        player.lastTime = video.currentTime;
        player.frames++;
      }
      var duration = isFinite(video.duration) ? video.duration : 0;
      values = [player.frames, video.currentTime, duration, video.videoWidth, video.videoHeight,
        (ready ? 1 : 0) | (!video.paused && !video.ended ? 2 : 0) | (video.paused ? 4 : 0) |
        (video.ended ? 8 : 0) | (player.error ? 16 : 0)];
    }
    for (var i = 0; i < values.length; i++)
      HEAPF64[(address >> 3) + i] = values[i];
  },

  // Into the texture bound to the context, of the given size: the video's own, or
  // smaller for large videos, which a canvas scales down first.
  // Browsers copy a frame from GPU to GPU only with texImage2D: 0.4 ms for 1920x1080, where
  // texSubImage2D can take 60 ms through the CPU. The engine's textures have a fixed size,
  // which texImage2D refuses, so the frame goes into a texture of the player's first.
  upload: function (id, gl, width, height) {
    var player = this.players[id];
    if (!player || player.video.readyState < 2 || player.video.videoWidth === 0)
      return;

    var source = player.video;
    if (source.videoWidth !== width || source.videoHeight !== height) {
      if (!player.canvas || player.canvas.width !== width || player.canvas.height !== height) {
        player.canvas = document.createElement('canvas');
        player.canvas.width = width;
        player.canvas.height = height;
        player.context = player.canvas.getContext('2d');
      }
      player.context.drawImage(source, 0, 0, width, height);
      source = player.canvas;
    }

    if (!player.texture) {
      player.gl = gl;
      player.texture = gl.createTexture();
      player.framebuffer = gl.createFramebuffer();
    }

    var texture = gl.getParameter(gl.TEXTURE_BINDING_2D);
    var framebuffer = gl.getParameter(gl.READ_FRAMEBUFFER_BINDING);

    gl.bindTexture(gl.TEXTURE_2D, player.texture);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.LINEAR); // There are no smaller levels.
    gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA, gl.RGBA, gl.UNSIGNED_BYTE, source);

    gl.bindFramebuffer(gl.READ_FRAMEBUFFER, player.framebuffer);
    gl.framebufferTexture2D(gl.READ_FRAMEBUFFER, gl.COLOR_ATTACHMENT0, gl.TEXTURE_2D, player.texture, 0);

    gl.bindTexture(gl.TEXTURE_2D, texture);
    gl.copyTexSubImage2D(gl.TEXTURE_2D, 0, 0, 0, 0, 0, width, height);
    gl.bindFramebuffer(gl.READ_FRAMEBUFFER, framebuffer);
  },

  // The average colour of the frame shown, as 0xRRGGBB.
  averageColor: function (id) {
    var player = this.players[id];
    if (!player || player.video.readyState < 2)
      return 0;

    if (!this.canvas) {
      this.canvas = document.createElement('canvas');
      this.canvas.width = this.canvas.height = 8;
      this.context = this.canvas.getContext('2d', { willReadFrequently: true });
    }
    this.context.drawImage(player.video, 0, 0, 8, 8);
    var pixels = this.context.getImageData(0, 0, 8, 8).data;
    var r = 0, g = 0, b = 0;
    for (var i = 0; i < pixels.length; i += 4) {
      r += pixels[i]; g += pixels[i + 1]; b += pixels[i + 2];
    }
    return ((Math.round(r / 64) << 16) | (Math.round(g / 64) << 8) | Math.round(b / 64)) >>> 0;
  },

  close: function (id) {
    var player = this.players[id];
    if (!player)
      return;

    player.video.pause();
    player.video.removeAttribute('src');
    player.video.load();
    player.video.remove();
    if (player.texture) {
      player.gl.deleteTexture(player.texture);
      player.gl.deleteFramebuffer(player.framebuffer);
    }
    if (player.objectUrl)
      URL.revokeObjectURL(player.objectUrl);
    delete this.players[id];
  },
};

// Text entry for touchscreens (see Specific/Platform/Web/TextEntryWeb.h): while a script
// asks for text, a field shows over the game. Tapping it brings up the device's keyboard,
// which a page can't do by itself. What is typed goes to the engine as it is typed, so the
// game shows it too, and the field goes once the script stops asking. For a screen that only
// Return or Escape closes, the field's buttons show alone.
// The field sits beside the canvas: a page that goes fullscreen has to do so with an
// element that holds both. Pages can style it by its id, tenWebTextEntry.
Module['preRun'].push(function () {
  var BACKSPACE = -1, CONFIRM = -2, CANCEL = -3; // TypedKey in TextEntryWeb.cpp.
  var form = null, field, confirm, cancel;
  var entry = 0;
  var sent = [];

  var type = function (key) { Module['_TENWebTypeKey'](key); };

  // The change since what was sent last: keyboards that swipe or suggest replace whole
  // words. Characters go one by one, without the accents the engine has no keys for.
  var update = function () {
    var text = Array.from(field.value.normalize('NFC'));
    var same = 0;
    while (same < text.length && same < sent.length && text[same] === sent[same])
      same++;
    for (var i = sent.length; i > same; i--)
      type(BACKSPACE);
    for (i = same; i < text.length; i++) {
      var plain = text[i].replace(/[\u2018\u2019]/, '\'').replace(/[\u201c\u201d]/, '"').replace(/[\u2013\u2014]/, '-');
      type(plain.normalize('NFD').codePointAt(0));
    }
    sent = text;
  };

  var finish = function (key) {
    type(key);
    // The text is the game's now: where the field stays, as over a terminal, the next one begins.
    field.value = '';
    sent = [];
    field.blur(); // Puts the device's keyboard away.
  };

  var create = function () {
    var button = 'font:inherit;color:inherit;background:#444;border:0;border-radius:6px;min-width:44px;padding:0 12px';
    form = document.createElement('form');
    form.id = 'tenWebTextEntry';
    form.style.cssText = 'position:fixed;z-index:3;left:50%;top:calc(6px + env(safe-area-inset-top));transform:translateX(-50%);' +
      'display:flex;gap:6px;height:44px;margin:0;padding:6px;border-radius:10px;' +
      'font:16px system-ui,sans-serif;color:#fff;background:rgba(0,0,0,.75)';

    // Smaller text than 16px makes Safari zoom the page to the field.
    field = document.createElement('input');
    field.type = 'text';
    field.placeholder = 'Tap to type';
    field.setAttribute('aria-label', 'Text for the game');
    field.enterKeyHint = 'done';
    field.autocomplete = 'off';
    field.setAttribute('autocorrect', 'off');
    field.spellcheck = false;
    field.style.cssText = 'flex:1;min-width:0;font:inherit;color:#fff;background:#222;border:1px solid #888;border-radius:6px;padding:0 10px';
    field.addEventListener('input', update);

    confirm = document.createElement('button');
    confirm.textContent = 'OK';
    confirm.style.cssText = button;

    cancel = document.createElement('button');
    cancel.type = 'button';
    cancel.textContent = '\u2715';
    cancel.setAttribute('aria-label', 'Cancel');
    cancel.style.cssText = button;
    cancel.addEventListener('click', function () { finish(CANCEL); });

    form.append(field, confirm, cancel);
    form.addEventListener('submit', function (event) {
      event.preventDefault();
      finish(CONFIRM);
    });

    // The engine reads the page's keys: these are the field's.
    ['keydown', 'keyup', 'keypress'].forEach(function (name) {
      form.addEventListener(name, function (event) {
        event.stopPropagation();
        // The game's text may hold more than was typed here.
        if (name === 'keydown' && event.key === 'Backspace' && field.value === '')
          type(BACKSPACE);
      });
    });
  };

  setInterval(function () {
    var state = runtimeInitialized ? Module['_TENWebGetTextEntry']() : 0;
    if (state === 0) {
      if (form)
        form.remove();
      return;
    }

    if (!form)
      create();
    if (entry !== state >> 3) {
      entry = state >> 3;
      field.value = '';
      sent = [];
    }
    field.hidden = !(state & 1);
    cancel.hidden = !(state & 2);
    confirm.hidden = !(state & 4);
    form.style.width = field.hidden ? 'auto' : 'min(22rem,64vw)';
    if (!form.isConnected)
      (Module['canvas'].parentElement || document.body).append(form);
  }, 200);
});

// The size the engine draws at (see Specific/Platform/Web/CanvasWeb.h): the canvas's on the
// screen, in the screen's own pixels, so that the picture shows one to one. A page measures in
// CSS pixels, of which a phone has two to three times fewer each way, and the browser's zoom
// changes how many. Only the browser knows exactly how many pixels an element got, as it fits
// it to whole ones; for browsers that don't tell, it is worked out.
// With Module.tenWebRenderScale the engine draws at that many times the size, to compare.
Module['preRun'].push(function () {
  var canvas = Module['canvas'];
  var shown = null;
  try {
    new ResizeObserver(function (entries) {
      var size = entries[entries.length - 1].devicePixelContentBoxSize[0];
      shown = [size.inlineSize, size.blockSize];
    }).observe(canvas, { box: 'device-pixel-content-box' });
  } catch (error) {
    // Not in this browser.
  }

  // Writes the width and the height at the address.
  Module['tenWebGetCanvasSize'] = function (address) {
    var box = canvas.getBoundingClientRect();
    var ratio = window.devicePixelRatio;
    var size = [Math.round(box.right * ratio) - Math.round(box.left * ratio),
      Math.round(box.bottom * ratio) - Math.round(box.top * ratio)];

    // A browser that shows the page as another device would (developer tools) counts its own
    // pixels, not that device's, so what it says only settles the rounding.
    if (shown && Math.abs(shown[0] - size[0]) <= 2 && Math.abs(shown[1] - size[1]) <= 2)
      size = shown;

    var scale = Module['tenWebRenderScale'] || 1;
    HEAP32[address >> 2] = Math.round(size[0] * scale);
    HEAP32[(address >> 2) + 1] = Math.round(size[1] * scale);
  };
});
