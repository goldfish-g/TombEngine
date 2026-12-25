#include "framework.h"
#include "Renderer/Renderer.h"

#include "Game/ArmsRace/ArmsRace.h"
#include "Renderer/RendererUtils.h"
#include "Renderer/SMAA/AreaTex.h"
#include "Renderer/SMAA/SearchTex.h"
#include "Scripting/Include/Flow/ScriptInterfaceFlowHandler.h"
#include "Specific/configuration.h"
#include "Specific/memory/Vector.h"
#include "Specific/trutils.h"
#include "Specific/Video/Video.h"
#include "Specific/EngineMain.h"
#include "Renderer/Native/DirectX11/DX11GraphicsDevice.h"
#include "Renderer/Native/WebGL2/WebGL2GraphicsDevice.h"
#include "Renderer/Graphics/VRAMTracker.h"

extern GameConfiguration g_Configuration;

using namespace TEN::Renderer::Utils;
using namespace TEN::Video;

namespace TEN::Renderer
{
	void Renderer::Initialize(const std::string& gameDir, int w, int h, bool windowed)
	{
		TENLog("Initializing renderer...", LogLevel::Info);

		_isWindowed = windowed;

		_graphicsDevice->Initialize();
		InitializeScreen(w, h, false);
		InitializeCommonTextures();

		// Load shaders.
		_shaders.LoadShaders(w, h);

		// Initialize input layout using first vertex shader.
		std::vector<RendererInputLayoutField> inputLayoutItems;
		inputLayoutItems.push_back({ VertexInputFormat::VI_RGB32_Float, 0, "POSITION" });
		inputLayoutItems.push_back({ VertexInputFormat::VI_RGBA8_Snorm, 0, "NORMAL" });
		inputLayoutItems.push_back({ VertexInputFormat::VI_RG32_Float, 0, "TEXCOORD" });
		inputLayoutItems.push_back({ VertexInputFormat::VI_RGBA8_Unorm, 0, "COLOR" });
		inputLayoutItems.push_back({ VertexInputFormat::VI_RGBA8_Snorm, 0, "TANGENT" });
		inputLayoutItems.push_back({ VertexInputFormat::VI_RGBA8_Snorm, 1, "NORMAL" });
		inputLayoutItems.push_back({ VertexInputFormat::VI_RGBA8_Uint, 0, "BONEINDICES" });
		inputLayoutItems.push_back({ VertexInputFormat::VI_RGBA8_Uint, 0, "BONEWEIGHTS" });
		inputLayoutItems.push_back({ VertexInputFormat::VI_R32_Uint, 0, "EFFECTS" });
		inputLayoutItems.push_back({ VertexInputFormat::VI_R32_Uint, 1, "EFFECTS" });

		auto roomShader = _shaders.Get(Shader::Rooms);
		_vertexInputLayout = _graphicsDevice->CreateInputLayout(inputLayoutItems, (IShader*)roomShader);
		
		// Initialize constant buffers.
		_cbCameraMatrices = CreateConstantBuffer<CCameraMatrixBuffer>();
		_cbObjects = CreateConstantBuffer<CObjectsBuffer>();
		_cbSky = CreateConstantBuffer<CSkyBuffer>();
		_cbShadowMap = CreateConstantBuffer<CShadowLightBuffer>();
		_cbRoom = CreateConstantBuffer<CRoomBuffer>();
		_animatedFramesBuffer = _graphicsDevice->CreateStructuredBuffer(
			sizeof(AnimatedFrame), MAX_ANIMATED_FRAMES, L"AnimatedFramesBuffer");
		_cbPostProcessBuffer = CreateConstantBuffer<CPostProcessBuffer>();
		_cbPerDraw = CreateConstantBuffer<CPerDrawBuffer>();
		_cbInstancedSpriteBuffer = CreateConstantBuffer<CInstancedSpriteBuffer>();
		_cbSMAABuffer = CreateConstantBuffer<CSMAABuffer>();

		// Prepare HUD Constant buffer.
		_cbHUDBar = CreateConstantBuffer<CHUDBarBuffer>();
		_cbHUD = CreateConstantBuffer<CHUDBuffer>();
		_stHUD.View = Matrix::CreateLookAt(Vector3::Zero, Vector3(0, 0, 1), Vector3(0, -1, 0));
		_stHUD.Projection = Matrix::CreateOrthographicOffCenter(0, DISPLAY_SPACE_RES.x, 0, DISPLAY_SPACE_RES.y, 0, 1.0f);
		UpdateConstantBuffer(&_stHUD, _cbHUD.get());
		_currentCausticsFrame = 0;

		// Preallocate lists.
		_lines2DToDraw = createVector<RendererLine2D>(MAX_LINES_2D);
		_lines3DToDraw = createVector<RendererLine3D>(MAX_LINES_3D);
		_triangles3DToDraw = createVector<RendererTriangle3D>(MAX_TRIANGLES_3D);

		for (auto& dynamicLightList : _dynamicLights)
			dynamicLightList = createVector<RendererLight>(MAX_DYNAMIC_LIGHTS);

		for (auto& item : _items)
			item.LightsToDraw = createVector<RendererLight*>(MAX_LIGHTS_PER_ITEM);

		_SMAAAreaTexture = _graphicsDevice->CreateTexture2D(AREATEX_WIDTH, AREATEX_HEIGHT, SurfaceFormat::SF_RG8_Unorm, (unsigned char*)areaTexBytes);
		_SMAASearchTexture = _graphicsDevice->CreateTexture2D(SEARCHTEX_WIDTH, SEARCHTEX_HEIGHT, SurfaceFormat::SF_R8_Unorm, (unsigned char*)searchTexBytes);

		CreateSSAONoiseTexture();
		InitializePostProcess();
		InitializeGameBars();
		InitializeSpriteQuad();
		InitializeSky();

		_sortedPolygonsVertices.reserve(MAX_TRANSPARENT_VERTICES);
		_sortedPolygonsIndices.reserve(MAX_TRANSPARENT_VERTICES);
		_sortedPolygonsVertexBuffer = _graphicsDevice->CreateVertexBuffer(MAX_TRANSPARENT_VERTICES, sizeof(Vertex), _sortedPolygonsVertices.data());
		_sortedPolygonsIndexBuffer = _graphicsDevice->CreateIndexBuffer(MAX_TRANSPARENT_VERTICES, _sortedPolygonsIndices.data());

		_spriteVertices.reserve(MAX_SPRITE_VERTICES);
		_spriteVertexBuffer = _graphicsDevice->CreateVertexBuffer(MAX_SPRITE_VERTICES, sizeof(Vertex), _spriteVertices.data());

		// Initialize video player.
		g_VideoPlayer.Initialize(gameDir, _graphicsDevice.get());

		_primitiveBatch = _graphicsDevice->InitializePrimitiveBatch();
		_spriteBatch = _graphicsDevice->InitializeSpriteBatch();
	}

	void Renderer::InitializePostProcess()
	{
		PostProcessVertex vertices[3];

		vertices[0].Position = Vector3(-1.0f, -1.0f, 1.0f);
		vertices[1].Position = Vector3(-1.0f, 3.0f, 1.0f);
		vertices[2].Position = Vector3(3.0f, -1.0f, 1.0f);

		vertices[0].UV = Vector2(0.0f, 1.0f);
		vertices[1].UV = Vector2(0.0f, -1.0f);
		vertices[2].UV = Vector2(2.0f, 1.0f);

		_fullscreenTriangleVertexBuffer = _graphicsDevice->CreateVertexBuffer(3, sizeof(PostProcessVertex), vertices);

		std::vector<RendererInputLayoutField> fields;

		fields.push_back({ VertexInputFormat::VI_RGB32_Float, 0, "POSITION" });
		fields.push_back({ VertexInputFormat::VI_RG32_Float, 0, "TEXCOORD" });
		fields.push_back({ VertexInputFormat::VI_RGBA32_Float, 0, "COLOR" });

		auto ppShader = _shaders.Get(Shader::PostProcess);

		_fullScreenVertexInputLayout = _graphicsDevice->CreateInputLayout(fields, (IShader*)ppShader);
	}

	void Renderer::CreateSSAONoiseTexture()
	{
		std::uniform_real_distribution<float> randomFloats(0.0, 1.0); // random floats between [0.0, 1.0]
		std::default_random_engine generator;
		for (unsigned int i = 0; i < 64; ++i)
		{
			Vector4 sample(
				randomFloats(generator) * 2.0 - 1.0,
				randomFloats(generator) * 2.0 - 1.0,
				randomFloats(generator),
				1.0f
			);
			sample.Normalize();
			sample *= randomFloats(generator);

			float scale = (float)i / 64.0;
			scale = Lerp(0.1f, 1.0f, scale * scale);
			sample *= scale;
			sample.w = 1.0f;

			_SSAOKernel.push_back(sample);
		}

		std::vector<Vector4> SSAONoise;
		for (unsigned int i = 0; i < 16; i++)
		{
			Vector4 noise(
				randomFloats(generator) * 2.0 - 1.0,
				randomFloats(generator) * 2.0 - 1.0,
				0.0f,
				1.0f);
			SSAONoise.push_back(noise);
		}

		_SSAONoiseTexture = _graphicsDevice->CreateTexture2D(4, 4, SurfaceFormat::SF_RGBA32_Float, SSAONoise.data());
	}

	void Renderer::InitializeSpriteQuad()
	{
		std::array<Vertex, 4> quadVertices;

		//Bottom Left
		quadVertices[0].Position = Vector3(-0.5, -0.5, 0);
		auto normal = Vector3(-1, -1, 1);
		normal.Normalize();
		quadVertices[0].Normal = PackVector3(normal);
		quadVertices[0].UV = Vector2(0, 1);
		quadVertices[0].Color = VectorColorToRGBA(NEUTRAL_COLOR);
		quadVertices[0].Effects = 3 << INDEX_IN_POLY_VERTEX_SHIFT;

		//Top Left 
		quadVertices[1].Position = Vector3(-0.5, 0.5, 0);
		normal = Vector3(-1, 1, 1);
		normal.Normalize();
		quadVertices[1].Normal = PackVector3(normal);
		quadVertices[1].UV = Vector2(0, 0);
		quadVertices[1].Color = VectorColorToRGBA(NEUTRAL_COLOR);
		quadVertices[1].Effects = 0 << INDEX_IN_POLY_VERTEX_SHIFT;

		//Top Right
		quadVertices[3].Position = Vector3(0.5, 0.5, 0);
		normal = Vector3(1, 1, 1);
		normal.Normalize();
		quadVertices[3].Normal = PackVector3(normal);
		quadVertices[3].UV = Vector2(1, 0);
		quadVertices[3].Color = VectorColorToRGBA(NEUTRAL_COLOR);
		quadVertices[3].Effects = 1 << INDEX_IN_POLY_VERTEX_SHIFT;

		//Bottom Right
		quadVertices[2].Position = Vector3(0.5, -0.5, 0);
		normal = Vector3(1, -1, 1);
		normal.Normalize();
		quadVertices[2].Normal = PackVector3(normal);
		quadVertices[2].UV = Vector2(1, 1);
		quadVertices[2].Color = VectorColorToRGBA(NEUTRAL_COLOR);
		quadVertices[2].Effects = 2 << INDEX_IN_POLY_VERTEX_SHIFT;

		_quadVertexBuffer = _graphicsDevice->CreateVertexBuffer(4, sizeof(Vertex), quadVertices.data());
	}

	void Renderer::InitializeSky()
	{
		auto vertices = std::vector<Vertex>(SKY_VERTICES_COUNT);
		auto indices = std::vector<int>(SKY_INDICES_COUNT);

		int size = SKY_SIZE;

		int lastVertex = 0;
		int lastIndex = 0;

		for (int x = 0; x < SKY_TILES_COUNT; x++)
		{
			for (int z = 0; z < SKY_TILES_COUNT; z++)
			{
				indices[lastIndex + 0] = lastVertex + 0;
				indices[lastIndex + 1] = lastVertex + 1;
				indices[lastIndex + 2] = lastVertex + 2;
				indices[lastIndex + 3] = lastVertex + 0;
				indices[lastIndex + 4] = lastVertex + 2;
				indices[lastIndex + 5] = lastVertex + 3;

				lastIndex += 6;

				vertices[lastVertex].Position.x = -size / 2.0f + x * 512.0f;
				vertices[lastVertex].Position.y = 0.0f;
				vertices[lastVertex].Position.z = -size / 2.0f + (z + 1) * 512.0f;
				vertices[lastVertex].UV.x = x / 20.0f;
				vertices[lastVertex].UV.y = (z + 1) / 20.0f;
				vertices[lastVertex].Color = VectorColorToRGBA(Vector4::One);

				lastVertex++;

				vertices[lastVertex].Position.x = -size / 2.0f + (x + 1) * 512.0f;
				vertices[lastVertex].Position.y = 0.0f;
				vertices[lastVertex].Position.z = -size / 2.0f + (z + 1) * 512.0f;
				vertices[lastVertex].UV.x = (x + 1) / 20.0f;
				vertices[lastVertex].UV.y = (z + 1) / 20.0f;
				vertices[lastVertex].Color = VectorColorToRGBA(Vector4::One);

				lastVertex++;

				vertices[lastVertex].Position.x = -size / 2.0f + (x + 1) * 512.0f;
				vertices[lastVertex].Position.y = 0.0f;
				vertices[lastVertex].Position.z = -size / 2.0f + z * 512.0f;
				vertices[lastVertex].UV.x = (x + 1) / 20.0f;
				vertices[lastVertex].UV.y = z / 20.0f;
				vertices[lastVertex].Color = VectorColorToRGBA(Vector4::One);

				lastVertex++;

				vertices[lastVertex].Position.x = -size / 2.0f + x * 512.0f;
				vertices[lastVertex].Position.y = 0.0f;
				vertices[lastVertex].Position.z = -size / 2.0f + z * 512.0f;
				vertices[lastVertex].UV.x = x / 20.0f;
				vertices[lastVertex].UV.y = z / 20.0f;
				vertices[lastVertex].Color = VectorColorToRGBA(Vector4::One);

				lastVertex++;
			}
		}

		_skyVertexBuffer = _graphicsDevice->CreateVertexBuffer(SKY_VERTICES_COUNT, sizeof(Vertex), vertices.data());
		_skyIndexBuffer = _graphicsDevice->CreateIndexBuffer(SKY_INDICES_COUNT, indices.data());
	}

	void Renderer::InitializeScreen(int w, int h, bool reset, bool resyncWindow)
	{
		// Cleanup resources
		SAFE_DELETE(_backBuffer);
		SAFE_DELETE(_renderTarget);
		SAFE_DELETE(_postProcessRenderTarget[0]);
		SAFE_DELETE(_postProcessRenderTarget[1]);
		SAFE_DELETE(_dumpScreenRenderTarget);
		SAFE_DELETE(_shadowMap);
		SAFE_DELETE(_depthRenderTarget);
		SAFE_DELETE(_normalsAndMaterialIndexRenderTarget);
		SAFE_DELETE(_emissiveAndRoughnessRenderTarget);
		SAFE_DELETE(_distortionRenderTarget);
		SAFE_DELETE(_dofRenderTarget[0]);
		SAFE_DELETE(_dofRenderTarget[1]);
		SAFE_DELETE(_dofRenderTarget[2]);
		SAFE_DELETE(_SSAORenderTarget);
		SAFE_DELETE(_SSAOBlurredRenderTarget);
		SAFE_DELETE(_glowRenderTarget[0]);
		SAFE_DELETE(_glowRenderTarget[1]);
		SAFE_DELETE(_legacyReflectionsRenderTarget);
		SAFE_DELETE(_skyboxRenderTarget);
		SAFE_DELETE(_SMAASceneRenderTarget);
		SAFE_DELETE(_SMAASceneSRGBRenderTarget);
		SAFE_DELETE(_SMAAEdgesRenderTarget);
		SAFE_DELETE(_SMAABlendRenderTarget);

		_smallerSceneSurfaces.clear();
		_currentSceneSurfaces = nullptr;
		_drawSize = Vector2i(w, h);
		
		_backBuffer = _graphicsDevice->InitializeSwapChain(w, h);

		// What the scene, menus and the inventory are drawn to at the screen's size.
		auto surfaces = SceneSurfaces{};
		surfaces.Size = _drawSize;
		while (CreateNextSceneSurface(surfaces));
		ExchangeSceneSurfaces(surfaces);
		
		_dumpScreenRenderTarget = _graphicsDevice->CreateRenderSurface2D(w, h, SurfaceFormat::SF_RGBA8_Unorm, false, DepthFormat::Depth32);  
		
		_shadowMap = _graphicsDevice->CreateRenderSurface2D(g_Configuration.ShadowMapSize, g_Configuration.ShadowMapSize, 6, SurfaceFormat::SF_R32_Float, DepthFormat::Depth32);
		_shadowMapViewport = { 0, 0, g_Configuration.ShadowMapSize, g_Configuration.ShadowMapSize, 0.0f, 1.0f };
		
		// Not of the scene's surfaces: it holds the last frame's picture, whatever the size of the next.
		int downscaledW = (w + POSTPROCESS_DOWNSCALE_FACTOR - 1) / POSTPROCESS_DOWNSCALE_FACTOR;
		int downscaledH = (h + POSTPROCESS_DOWNSCALE_FACTOR - 1) / POSTPROCESS_DOWNSCALE_FACTOR;
		_legacyReflectionsRenderTarget = _graphicsDevice->CreateRenderSurface2D(downscaledW, downscaledH, SurfaceFormat::SF_RGBA8_Unorm, false, DepthFormat::None);
		
		_skyboxRenderTarget = _graphicsDevice->CreateRenderSurface2D(ROOM_AMBIENT_MAP_SIZE, ROOM_AMBIENT_MAP_SIZE, 2, SurfaceFormat::SF_RGBA8_Unorm, DepthFormat::Depth32);

		// Initialize viewport
		_viewport = { 0, 0, w, h, 0.0f, 1.0f };

		// Keep cached render views in sync with the new screen size. Gameplay rebuilds these
		// via UpdateCameraMatrices() every frame, but title/pause paths reuse the last values
		// and otherwise would blit the scene through a stale viewport after a window resize.
		for (auto* view : { &_gameCamera, &_oldGameCamera, &_currentGameCamera })
		{
			view->Viewport.X = 0;
			view->Viewport.Y = 0;
			view->Viewport.Width = w;
			view->Viewport.Height = h;

			view->Camera.ViewSize = Vector2((float)w, (float)h);
			view->Camera.InvViewSize = Vector2(1.0f / w, 1.0f / h);
			view->Camera.Projection = Matrix::CreatePerspectiveFieldOfView(view->Camera.FOV, (float)w / (float)h, view->Camera.NearPlane, view->Camera.FarPlane);
			view->Camera.ViewProjection = view->Camera.View * view->Camera.Projection;
			view->Camera.Frustum.Update(view->Camera.View, view->Camera.Projection);
		}

		// Skip when the resize came from a user window drag: the window is already at the
		// target size and SetFullScreen() would recenter/raise the window mid-drag.
		if (resyncWindow)
			SetFullScreen();
	}

	// Creates one more of the set's surfaces. Returns false once it has them all.
	bool Renderer::CreateNextSceneSurface(SceneSurfaces& surfaces)
	{
		int w = surfaces.Size.x;
		int h = surfaces.Size.y;

		auto create = [&](int width, int height, SurfaceFormat format = SurfaceFormat::SF_RGBA8_Unorm, bool isTypeless = false, DepthFormat depthFormat = DepthFormat::None)
		{
			return _graphicsDevice->CreateRenderSurface2D(width, height, format, isTypeless, depthFormat);
		};

		int halfWidth  = (w + POSTPROCESS_DOWNSCALE_FACTOR - 1) / POSTPROCESS_DOWNSCALE_FACTOR;
		int halfHeight = (h + POSTPROCESS_DOWNSCALE_FACTOR - 1) / POSTPROCESS_DOWNSCALE_FACTOR;
		int glowWidth  = (w + GLOW_DOWNSCALE_FACTOR - 1) / GLOW_DOWNSCALE_FACTOR;
		int glowHeight = (h + GLOW_DOWNSCALE_FACTOR - 1) / GLOW_DOWNSCALE_FACTOR;

		// Ambient occlusion takes 64 samples a pixel, most of what a scene of few objects costs on a
		// phone, and is blurred after. On screens of many small pixels it is drawn at half the scene's
		// width and height, but at no fewer pixels than a scene ever has there. Where that is as many
		// as the screen has, as on most desktops, it is drawn at the scene's size as ever.
		float smallestScale = _graphicsDevice->GetSmallestSceneScale();
		int occlusionWidth	= std::min(w, std::max((w + 1) / 2, (int)round(_graphicsDevice->GetScreenWidth() * smallestScale)));
		int occlusionHeight = std::min(h, std::max((h + 1) / 2, (int)round(_graphicsDevice->GetScreenHeight() * smallestScale)));

		switch (surfaces.CreatedCount++)
		{
		case 0:
			surfaces.RenderTarget = create(w, h, SurfaceFormat::SF_RGBA8_Unorm, false, DepthFormat::Depth32);
			return true;

		case 1:
			surfaces.PostProcess[0] = create(w, h);
			return true;

		case 2:
			surfaces.PostProcess[1] = create(w, h);
			return true;

		case 3:
			surfaces.Depth = create(w, h, SurfaceFormat::SF_R32_Float);
			return true;

		case 4:
			surfaces.NormalsAndMaterialIndex = create(w, h);
			return true;

		case 5:
			surfaces.EmissiveAndRoughness = create(w, h);
			return true;

		case 6:
			surfaces.SSAO		 = create(occlusionWidth, occlusionHeight);
			surfaces.SSAOBlurred = create(occlusionWidth, occlusionHeight);
			_graphicsDevice->SetAlwaysFiltered(surfaces.SSAOBlurred->GetRenderTarget());
			return true;

		case 7:
			surfaces.DistortionViewport = { 0, 0, halfWidth, halfHeight, 0.0f, 1.0f };
			surfaces.DofViewport		= surfaces.DistortionViewport;
			surfaces.Distortion			= create(halfWidth, halfHeight);
			for (auto& target : surfaces.Dof)
				target = create(halfWidth, halfHeight);

			for (auto& target : surfaces.Glow)
				target = create(glowWidth, glowHeight);

			return true;

		case 8:
			surfaces.SMAAScene	   = create(w, h, SurfaceFormat::SF_RGBA8_Unorm, true);
			surfaces.SMAASceneSRGB = _graphicsDevice->CreateRenderSurface2D(surfaces.SMAAScene.get(), SurfaceFormat::SF_RGBA8_Unorm_Srgb);
			return true;

		case 9:
			surfaces.SMAAEdges = create(w, h, SurfaceFormat::SF_RG8_Unorm);
			surfaces.SMAABlend = create(w, h);
			TENLog(fmt::format("Scene surfaces: {}x{}, ambient occlusion {}x{}.", w, h, occlusionWidth, occlusionHeight), LogLevel::Info);
			return false;

		default:
			surfaces.CreatedCount--;
			return false;
		}
	}

	// Puts the set in use, and what was in use into it.
	void Renderer::ExchangeSceneSurfaces(SceneSurfaces& surfaces)
	{
		std::swap(_drawSize, surfaces.Size);
		std::swap(_distortionViewport, surfaces.DistortionViewport);
		std::swap(_dofViewport, surfaces.DofViewport);

		std::swap(_renderTarget, surfaces.RenderTarget);
		std::swap(_postProcessRenderTarget[0], surfaces.PostProcess[0]);
		std::swap(_postProcessRenderTarget[1], surfaces.PostProcess[1]);
		std::swap(_depthRenderTarget, surfaces.Depth);
		std::swap(_normalsAndMaterialIndexRenderTarget, surfaces.NormalsAndMaterialIndex);
		std::swap(_emissiveAndRoughnessRenderTarget, surfaces.EmissiveAndRoughness);
		std::swap(_SSAORenderTarget, surfaces.SSAO);
		std::swap(_SSAOBlurredRenderTarget, surfaces.SSAOBlurred);
		std::swap(_distortionRenderTarget, surfaces.Distortion);

		for (int i = 0; i < 3; i++)
			std::swap(_dofRenderTarget[i], surfaces.Dof[i]);

		for (int i = 0; i < 2; i++)
			std::swap(_glowRenderTarget[i], surfaces.Glow[i]);

		std::swap(_SMAASceneRenderTarget, surfaces.SMAAScene);
		std::swap(_SMAASceneSRGBRenderTarget, surfaces.SMAASceneSRGB);
		std::swap(_SMAAEdgesRenderTarget, surfaces.SMAAEdges);
		std::swap(_SMAABlendRenderTarget, surfaces.SMAABlend);
	}

	// The set for the share of the screen's size the device asks for; null for the screen's size. One
	// that isn't there yet is created over a few frames, while scenes go on at the size they had: the
	// browser would skip a frame or two for all at once.
	Renderer::SceneSurfaces* Renderer::SelectSceneSurfaces()
	{
		constexpr auto SETS_MAX			  = 2;
		constexpr auto SURFACES_PER_SCENE = 2;
		constexpr auto UNUSED_SCENES_MAX  = 1800;

		_sceneCount++;

		auto screenSize = Vector2i(_graphicsDevice->GetScreenWidth(), _graphicsDevice->GetScreenHeight());
		float scale		= std::clamp(_graphicsDevice->GetSceneScale(), 0.1f, 1.0f);
		auto size		= Vector2i(std::max(1, (int)round(screenSize.x * scale)), std::max(1, (int)round(screenSize.y * scale)));

		if (size == screenSize)
		{
			_currentSceneSurfaces = nullptr;
		}
		else
		{
			SceneSurfaces* wanted = nullptr;
			for (auto& surfaces : _smallerSceneSurfaces)
			{
				if (surfaces->Size == size)
					wanted = surfaces.get();
			}

			if (wanted == nullptr)
			{
				// The one not drawn to for longest makes room.
				while ((int)_smallerSceneSurfaces.size() >= SETS_MAX)
				{
					auto oldest = std::min_element(_smallerSceneSurfaces.begin(), _smallerSceneSurfaces.end(), [this](const auto& a, const auto& b)
					{
						return ((a.get() == _currentSceneSurfaces) ? UINT_MAX : a->LastUsedScene) < ((b.get() == _currentSceneSurfaces) ? UINT_MAX : b->LastUsedScene);
					});
					_smallerSceneSurfaces.erase(oldest);
				}

				_smallerSceneSurfaces.push_back(std::make_unique<SceneSurfaces>());
				wanted = _smallerSceneSurfaces.back().get();
				wanted->Size = size;
			}

			bool isComplete = false;
			for (int i = 0; i < SURFACES_PER_SCENE && !isComplete; i++)
				isComplete = !CreateNextSceneSurface(*wanted);

			wanted->LastUsedScene = _sceneCount;
			if (isComplete)
				_currentSceneSurfaces = wanted;
		}

		// A size not drawn at for long gives its memory back.
		auto isUnused = [this](const auto& surfaces)
		{
			return (surfaces.get() != _currentSceneSurfaces && _sceneCount - surfaces->LastUsedScene > UNUSED_SCENES_MAX);
		};
		_smallerSceneSurfaces.erase(std::remove_if(_smallerSceneSurfaces.begin(), _smallerSceneSurfaces.end(), isUnused), _smallerSceneSurfaces.end());

		if (_currentSceneSurfaces != nullptr)
			_currentSceneSurfaces->LastUsedScene = _sceneCount;

		_graphicsDevice->SetDrawnSceneScale((_currentSceneSurfaces != nullptr) ? ((float)_currentSceneSurfaces->Size.x / screenSize.x) : 1.0f);
		return _currentSceneSurfaces;
	}

	void Renderer::SetLogo(const char* path)
	{
		_logo = SetTextureOrDefault(GetAssetPath(path));
	}

	void Renderer::InitializeCommonTextures()
	{
		// Initialize font.
		auto fontPath = GetAssetPath("Textures/Font.spritefont");
		if (!std::filesystem::is_regular_file(fontPath))
			throw std::runtime_error("Font not found; path " + fontPath + " is missing.");

		_gameFont = _graphicsDevice->InitializeSpriteFont(fontPath);

		// Initialize common textures.
		SetLogo(ArmsRace::GetLogoPath());
		_loadingBarBorder = SetTextureOrDefault(GetAssetPath("Textures/LoadingBarBorder.png"));
		_loadingBarInner = SetTextureOrDefault(GetAssetPath("Textures/LoadingBarInner.png"));
		_whiteTexture = SetTextureOrDefault(GetAssetPath("Textures/WhiteSprite.png"));

		_whiteSprite.Height = _whiteTexture->GetHeight();
		_whiteSprite.Width = _whiteTexture->GetWidth();
		_whiteSprite.UV[0] = Vector2(0.0f, 0.0f);
		_whiteSprite.UV[1] = Vector2(1.0f, 0.0f);
		_whiteSprite.UV[2] = Vector2(1.0f, 1.0f);
		_whiteSprite.UV[3] = Vector2(0.0f, 1.0f);
		_whiteSprite.Texture = _whiteTexture.get();
	}

	void Renderer::Create()
	{
		TENLog("Creating renderer native device...", LogLevel::Info);

#ifdef SDL_PLATFORM_EMSCRIPTEN
		_graphicsDevice = std::make_unique<TEN::Renderer::Native::WebGL2::WebGL2GraphicsDevice>();
#else
		_graphicsDevice = std::make_unique<TEN::Renderer::Native::DirectX11::DX11GraphicsDevice>();
#endif
		_graphicsDevice->CreateDevice();

		// Instanced draws in batches the device's constant buffers can hold.
		int maxBufferSize = _graphicsDevice->GetMaxConstantBufferSize();
		_staticMeshBucketSize = std::clamp((maxBufferSize - (int)offsetof(CObjectsBuffer, Objects)) / (int)sizeof(ObjectData), 1, INSTANCED_STATIC_MESH_BUCKET_SIZE);
		_spriteBucketSize = std::clamp(maxBufferSize / (int)sizeof(InstancedSprite), 1, INSTANCED_SPRITES_BUCKET_SIZE);

		// Populate adapter info and store in VRAM tracker.
		_adapterInfo = _graphicsDevice->GetAdapterInfo();
		Graphics::VRAMTracker::Get().SetAdapterInfo(_adapterInfo);

		// Initialize shader manager.
		_shaders.Initialize(_graphicsDevice.get());
	}

	void Renderer::ToggleFullScreen(bool force)
	{
		_isWindowed = force ? false : !_isWindowed;
		SetFullScreen();
	}

	void Renderer::SetFullScreen()
	{
		auto window = g_Platform->GetSDL3Window();

		if (!_isWindowed)
		{
			SDL_SetWindowAlwaysOnTop(window, true);
			SDL_SetWindowFullscreen(window, true);

			SDL_SyncWindow(window);
		}
		else
		{
			SDL_SetWindowFullscreen(window, false);
			SDL_SetWindowAlwaysOnTop(window, false);
			SDL_SetWindowBordered(window, true);

#ifndef SDL_PLATFORM_EMSCRIPTEN // The page sizes and places the canvas.
			SDL_SetWindowSize(window, _graphicsDevice->GetScreenWidth(), _graphicsDevice->GetScreenHeight());
			SDL_SetWindowPosition(window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
#endif

			SDL_RestoreWindow(window);
			SDL_RaiseWindow(window);
			SDL_SyncWindow(window);
		}
	}
}
