#pragma once

#ifdef SDL_PLATFORM_EMSCRIPTEN

#include <GLES3/gl3.h>

#include "Renderer/Graphics/Vertices/Vertex.h"
#include "Renderer/Native/WebGL2/WebGL2Objects.h"
#include "Renderer/Native/WebGL2/WebGL2ShaderLibrary.h"
#include "Renderer/Structures/RendererViewport.h"

namespace TEN::Renderer::Native::WebGL2
{
    using namespace TEN::Renderer::Graphics::Vertices;
    using namespace TEN::Renderer::Structures;

    constexpr auto MAX_CONSTANT_BUFFER_REGISTERS = 16;
    constexpr auto LIST_UNIFORM_BUFFERS = 4;
    constexpr auto MAX_TEXTURE_REGISTERS		 = 32;
    constexpr auto MAX_SAMPLER_REGISTERS		 = 16;
    constexpr auto MAX_RENDER_TARGETS			 = 8;
    constexpr auto MAX_TEXTURE_UNITS			 = 16;
    constexpr auto MAX_VERTEX_ATTRIBUTES		 = 16;

    // Rasterizer states the engine uses: Direct3D's default one (after ClearState),
    // the engine's own three, which all enable the scissor test, and DirectXTK's
    // sprite state.
    struct RasterState
    {
        GLenum CullFace = GL_BACK; // 0 for none.
        bool   Scissor	= false;
    };

    struct DepthStencilState
    {
        bool   Enable = true;
        bool   Write  = true;
        GLenum Func	  = GL_LESS;
    };

    struct BlendState
    {
        bool   Enable	 = false;
        GLenum SrcColor	 = GL_ONE;
        GLenum DstColor	 = GL_ZERO;
        GLenum OpColor	 = GL_FUNC_ADD;
        GLenum SrcAlpha	 = GL_ONE;
        GLenum DstAlpha	 = GL_ZERO;
        GLenum OpAlpha	 = GL_FUNC_ADD;
    };

    struct SpriteVertex2D
    {
        float Position[2];
        float UV[2];
        float Color[4];
    };

    struct SpriteDraw
    {
        NativeTexture*				Texture	 = nullptr;
        std::vector<SpriteVertex2D> Vertices = {}; // Six per sprite.
    };

    // Main thread: the texture unit glActiveTexture selects and the buffer bound to the
    // GL_UNIFORM_BUFFER target, set only when they change (WebGL calls cost on phones, and
    // draws mostly set them as they are). Every such call goes through these.
    void SelectTextureUnit(int unit);
    void BindUniformBufferTarget(GLuint buffer);
    void BindUniformBufferBase(int index, GLuint buffer); // Binds the target too, as GL does.
    void BindUniformBufferRange(int index, GLuint buffer, int offset, int size); // The same.
    void ForgetUniformBuffer(GLuint buffer); // Before deleting a buffer, whose number GL may give again.

    // WebGL work the executor did, counted for the page's frame report (TENWebGetFrameStat).
    enum class ExecutorCount
    {
        Draws,
        InputSetups,
        AttributePointers,
        BufferUploads,
        BufferBinds,
        TextureBinds,
        ProgramSwitches,
        MergedDraws, // Engine draws merged into the one before (see Executor::DrawIndexed).

        Count
    };

    // Runs recorded commands with WebGL 2 on the browser's main thread, keeping the
    // state Direct3D 11 would have and applying it to GL when something is drawn.
    class Executor
    {
    private:
        ShaderLibrary* _shaders = nullptr;
        bool		   _floatLinear = false;
        int			   _dataTextureWidth = 2048;

        // Direct3D state.
        const ShaderStageInfo* _stages[STAGE_COUNT] = {};

        // The indexed draw held back to merge the next into (see DrawIndexed). No count: none.
        bool _mergeDraws	   = true;
        int _pendingCount	   = 0;
        int _pendingBaseIndex  = 0;
        int _pendingBaseVertex = 0;
        float				   _smaaMetrics[4]		= {};
        NativeInputLayout*	   _inputLayout			= nullptr;
        NativeBuffer*		   _vertexBuffer		= nullptr;
        int					   _vertexStride		= 0;
        NativeBuffer*		   _indexBuffer			= nullptr;
        GLenum				   _topology			= GL_TRIANGLES;
        NativeConstantBuffer*  _constantBuffers[STAGE_COUNT][MAX_CONSTANT_BUFFER_REGISTERS] = {};
        NativeTexture*		   _textures[STAGE_COUNT][MAX_TEXTURE_REGISTERS] = {};
        GLuint				   _samplers[MAX_SAMPLER_REGISTERS] = {};
        GLuint				   _pointSamplers[MAX_SAMPLER_REGISTERS] = {};
        int					   _samplerFilter = -1; // pointFilter slots s1-s6 were last set for; -1: never.

        NativeTexture* _renderTargets[MAX_RENDER_TARGETS]	   = {};
        int			   _renderTargetLayers[MAX_RENDER_TARGETS] = {};
        int			   _renderTargetCount					   = 0;
        NativeTexture* _depthTarget							   = nullptr;
        int			   _depthLayer							   = 0;

        BlendState		  _blend	= {};
        DepthStencilState _depth	= {};
        RasterState		  _raster	= {};
        RendererViewport  _viewport = {};
        int				  _scissor[4] = {}; // Left, top, right, bottom.
        float			  _depthBiasUnits = 0.0f; // glPolygonOffset (SetDepthBias): none.
        float			  _depthBiasSlope = 0.0f;

        // What GL has, to skip calls that change nothing.
        bool   _framebufferDirty = true;
        bool   _blendDirty		 = true;
        bool   _depthDirty		 = true;
        bool   _rasterDirty		 = true;
        bool   _depthBiasDirty	 = true;
        bool   _viewportDirty	 = true;
        bool   _scissorDirty	 = true;
        bool   _inputsDirty		 = true;
        GLuint _currentProgram	 = 0;
        GLuint _currentFramebuffer = 0;
        GLuint _boundTextures[MAX_TEXTURE_UNITS] = {};
        GLuint _boundSamplers[MAX_TEXTURE_UNITS] = {};
        GLuint _boundUniformBuffers[MAX_CONSTANT_BUFFER_REGISTERS] = {};
        int	   _boundUniformOffsets[MAX_CONSTANT_BUFFER_REGISTERS] = {}; // Of a range; NO_VALUE: the whole buffer.
        int	   _boundUniformSizes[MAX_CONSTANT_BUFFER_REGISTERS]   = {};
        GLuint _boundElementBuffer = 0;
        bool   _enabledAttributes[MAX_VERTEX_ATTRIBUTES] = {};
        const Program* _inputsProgram = nullptr;
        int			   _inputsBaseVertex = 0;

        std::map<std::vector<GLuint>, GLuint> _framebuffers = {};
        std::map<GLuint, unsigned int>		  _drawBufferMasks = {};

        // Objects of the executor itself.
        GLuint _vertexArray		 = 0;
        GLuint _zeroTextures[4]	 = {}; // 2D, 2D array, 3D, cube.
        GLuint _zeroUniformBuffer = 0;
        GLuint _fetchSampler	 = 0;
        GLuint _defaultSampler	 = 0;
        GLuint _pointWrapSampler = 0;
        GLuint _linearWrapSampler  = 0;
        GLuint _linearClampSampler = 0;
        GLuint _anisotropicWrapSampler	= 0;
        GLuint _anisotropicClampSampler = 0;
        GLuint _pointClampSampler = 0;
        GLuint _spriteProgram	 = 0;
        GLint  _spriteViewportLocation = -1;
        GLuint _srgbCopyProgram	 = 0;
        GLuint _depthCopyProgram = 0;
        GLuint _streamBuffer	 = 0;
        NativeBuffer		 _streamNative = {};
        NativeConstantBuffer _smaaBuffer   = {};
        std::vector<unsigned char> _repackBuffer = {};

        // The contents constant buffers are given in a list of commands go to the GPU at once,
        // before its first draw, and each draw is bound to its part of them (see BeginList). The
        // lists take turns with a few buffers, so that none is written while the GPU may still
        // read it for an earlier frame.
        GLuint				 _listUniformBuffers[LIST_UNIFORM_BUFFERS]		   = {};
        int					 _listUniformBufferSizes[LIST_UNIFORM_BUFFERS]	   = {};
        int					 _listUniformBuffer = 0;
        const unsigned char* _listUniforms		= nullptr;
        std::vector<NativeConstantBuffer*> _listConstantBuffers = {}; // Those given contents in the list.

        void FetchFromList(NativeConstantBuffer& buffer);

        GLuint GetFramebuffer(NativeTexture* const* targets, const int* layers, int count, NativeTexture* depth, int depthLayer);
        void   BindFramebuffer(GLuint framebuffer);
        void   ApplyFramebuffer(unsigned int outputMask);
        void   SetDrawBufferMask(GLuint framebuffer, int count, unsigned int mask);
        void   ApplyFixedFunction();
        void   ApplyConstantBuffers(const Program& program);
        void   ApplyTextures(Program& program);
        void   ApplyUsedPart(const Program& program, ProgramUnit& unit, const NativeTexture* texture, GLuint sampler);
        void   ApplyVertexInputs(const Program& program, int baseVertex);
        void   UploadConstantBuffer(NativeConstantBuffer& buffer, const BlockLayout& layout);
        void   RefreshView(NativeTexture* view);
        bool   IsBoundAsOutput(const NativeTexture* texture) const;
        void   MarkOutputsWritten();
        bool   PrepareDraw(int baseVertex);
        void   IssueDrawIndexed(int count, int baseIndex, int baseVertex, int instances);
        void   InvalidateGLState();
        void   BindTextureUnit(int unit, GLenum target, GLuint texture, GLuint sampler);
        GLuint GetZeroTexture(GLenum target) const;
        GLuint CreateSampler(GLint minFilter, GLint magFilter, GLint wrap, float maxLod, float anisotropy);
        GLuint CreateInternalProgram(const char* vertexSource, const char* pixelSource);

    public:
        unsigned long long Counts[(int)ExecutorCount::Count] = {}; // Since the start.

        void Initialize(ShaderLibrary* shaders, bool floatLinear, float maxAnisotropy);

        // Once the game's shaders are loaded: the samplers they declare themselves.
        void CreateEffectSamplers();
        void Release();

        // State, as the device methods of the same names set it in Direct3D 11.
        void SetBlendState(const BlendState& state);
        void SetDepthState(const DepthStencilState& state);
        void SetRasterState(const RasterState& state);
        void SetDepthBias(float units, float slope);
        void SetViewport(const RendererViewport& viewport);
        void SetScissor(int left, int top, int right, int bottom);
        void SetPrimitiveType(GLenum topology);
        void SetInputLayout(NativeInputLayout* layout);
        void SetVertexBuffer(NativeBuffer* buffer, int stride);
        void SetIndexBuffer(NativeBuffer* buffer);
        void SetShaderStage(int stage, const ShaderStageInfo* info, const float* smaaMetrics);
        void SetConstantBuffer(int stage, int reg, NativeConstantBuffer* buffer);
        void SetTexture(int stage, int reg, NativeTexture* texture);
        void SetSamplers(bool pointFilter);
        void SetRenderTargets(NativeTexture* const* targets, const int* layers, int count, NativeTexture* depth, int depthLayer);

        // Has a texture read, copied and refreshed as if it were of that size, which its first pixels
        // are. What is drawn to it keeps to that part by the viewport.
        void SetUsedSize(NativeTexture* texture, int width, int height);
        void SetContents(NativeTexture* texture, NativeTexture* contents);
        void LimitClear(const NativeTexture& target);
        void ClearState();

        // Work.

        // An indexed draw without instances is held back: the next one merges into it when
        // nothing changed in between and its indices follow on (a moveable's meshes, drawn one
        // after another with the same state, become one draw; WebGL draws cost much more
        // than Direct3D 11's). State setters issue it before changing anything, and so does
        // any other command (CommandList::ExecuteAndClear calls FlushPendingDraw).
        void DrawIndexed(int count, int baseIndex, int baseVertex, int instances);
        void FlushPendingDraw();

        // Around the commands of a list. The first takes the contents of the constant buffers in it:
        // written into a buffer of their own one by one between the draws, a buffer still in use
        // each time, they made the driver of a phone keep a copy of the whole buffer (64 KB for the
        // objects') for each. A scene of 4,000 draws needed more memory than it had, and the browser
        // took the graphics away.
        void BeginList(const unsigned char* uniforms, int size);
        void EndList();
        CommandListHooks GetListHooks();

        void DrawArrays(int count, int baseVertex, int instances);
        void DrawPrimitives(const std::vector<Vertex>& vertices, GLenum topology);
        void DrawSprites(const std::vector<SpriteDraw>& draws, const BlendState& blend);
        void ClearColor(NativeTexture* target, int layer, const float* color);
        void ClearDepthStencil(NativeTexture* target, int layer, bool depth, bool stencil, float depthValue, int stencilValue);
        void CopyTexture(NativeTexture* source, NativeTexture* destination);

        // Copies a depth texture into a single-channel float render target, the depth as it is
        // (Direct3D's z / w, which the converted shaders keep).
        void CopyDepthToColor(NativeTexture* depth, NativeTexture* target);

        void Present(NativeTexture* backBuffer);
        void UpdateConstantBuffer(NativeConstantBuffer* buffer, std::vector<unsigned char>& data);

        // The same with contents that are in the uniform data of the list, from an offset.
        void UpdateConstantBuffer(NativeConstantBuffer* buffer, int offset, int unread, int size);
        void ReadPixels(NativeTexture* source, std::vector<unsigned char>& pixels);

        // Binds an index buffer to fill it. That changes the vertex array's binding, which is tracked here.
        void BindElementBufferForUpload(GLuint buffer);

        // Drops every reference to a texture about to be deleted.
        void Forget(NativeTexture* texture);
        void Forget(NativeConstantBuffer* buffer);
        void Forget(NativeBuffer* buffer);
        void Forget(NativeInputLayout* layout);
    };
}

#endif
