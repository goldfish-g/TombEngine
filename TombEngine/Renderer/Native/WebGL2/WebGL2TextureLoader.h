#pragma once

#ifdef SDL_PLATFORM_EMSCRIPTEN

#include <cstdlib>
#include <GLES3/gl3.h>
#include <memory>

#include "Renderer/Graphics/PictureSurface.h"

namespace TEN::Renderer::Native::WebGL2
{
    // Compressed formats the browser can sample, found when the context is made.
    struct TextureCapabilities
    {
        bool S3tc	  = false;
        bool S3tcSrgb = false;
        bool Rgtc	  = false;
        bool Bptc	  = false;
        bool Etc2	  = false;
    };

    // The bytes of a picture. Those stb_image decoded are taken over rather than copied: the
    // pixels of one large texture fill 64 MB.
    class TextureBytes
    {
    public:
        TextureBytes() = default;
        explicit TextureBytes(size_t size) : TextureBytes((unsigned char*)calloc(std::max(size, (size_t)1), 1), size) {}
        TextureBytes(unsigned char* data, size_t size) : _data(data, free), _size(size)
        {
            if (data == nullptr)
                throw std::bad_alloc();
        }

        unsigned char*       data()       { return _data.get(); }
        const unsigned char* data() const { return _data.get(); }
        size_t               size() const { return _size; }

        unsigned char&       operator[](size_t index)       { return _data.get()[index]; }
        const unsigned char& operator[](size_t index) const { return _data.get()[index]; }

    private:
        std::shared_ptr<unsigned char> _data = nullptr;
        size_t                         _size = 0;
    };

    struct TextureLevel
    {
        int Width  = 0;
        int Height = 0;
        TextureBytes Data = {};
    };

    // A picture decoded for upload: either the blocks of a compressed format the
    // browser takes as they are, or pixels.
    struct DecodedTexture
    {
        bool   Valid		  = false;
        int	   Width		  = 0;
        int	   Height		  = 0;
        GLenum InternalFormat = GL_RGBA8;
        GLenum Format		  = GL_RGBA;
        GLenum Type			  = GL_UNSIGNED_BYTE;
        bool   Compressed	  = false;
        bool   GenerateMips	  = false;
        std::vector<TextureLevel> Levels = {};
    };

    // Decodes a DDS file the way DirectXTK's DDSTextureLoader does, or another
    // picture the way its WICTextureLoader does on Windows, mips included. Looks at areas of it (left,
    // top, right and bottom in fractions of the picture) as well.
    DecodedTexture DecodeTextureFile(const unsigned char* data, int size, const TextureCapabilities& capabilities,
                                     const std::vector<Vector4>& areas, std::vector<TEN::Renderer::Graphics::PictureSurface>& surfaces);

    // Decodes the texture of a DirectXTK sprite font, given as a DXGI format.
    DecodedTexture DecodeDxgiPixels(int dxgiFormat, int width, int height, int stride, int rows,
                                    const unsigned char* data, const TextureCapabilities& capabilities);

    int GetLevelCount(int width, int height);
}

#endif
