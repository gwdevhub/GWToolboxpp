#pragma once
#include <d3d9.h>
#include <utility>
#include <vector>
#include <GWCA/GameContainers/GamePos.h>

struct IDirect3DDevice9;
struct IDirect3DVertexBuffer9;
typedef unsigned long DWORD;

#define D3DFVF_CUSTOMVERTEX D3DFVF_XYZ | D3DFVF_DIFFUSE
#define D3DFVF_TEXTUREDVERTEX D3DFVF_XYZ | D3DFVF_DIFFUSE | D3DFVF_TEX1

typedef GW::Vec2f D3DVec2f;

struct D3DVertex {
    float x;
    float y;
    float z;
    DWORD color;
    D3DVertex() = default;
    D3DVertex(float x, float y, float z, DWORD color);
    D3DVertex(float x, float y, DWORD color);
};

std::vector<D3DVertex> D3DThickPolyline(const std::vector<D3DVertex>& centre, float thickness);

struct D3DVertexTextured {
    float x;
    float y;
    float z;
    DWORD color;
    float u;
    float v;
};

struct D3DTriangle {
    D3DVertex v[3];
};

template <size_t N>
struct D3DShape {
    D3DTriangle t[N];
};

struct D3DQuad : D3DShape<2> {
    D3DQuad(const D3DVec2f& tl, const D3DVec2f& br, DWORD color);
};

struct D3DLine : D3DShape<2> {
    D3DLine(const D3DVec2f& a, const D3DVec2f& b, float thickness, DWORD color);
};

struct D3DDiamond : D3DShape<2> {
    D3DDiamond(const D3DVec2f& pos, float radius, DWORD color);
};

struct D3DVelocityArrow : D3DShape<1> {
    bool valid = false;
    D3DVelocityArrow(const D3DVec2f& pos, const D3DVec2f& velocity, float length, float half_width, DWORD color);
    bool Valid() const { return valid; }
};


class D3DVertexBuffer {
public:
    D3DVertexBuffer() = default;
    virtual ~D3DVertexBuffer();

    // buffer is a COM pointer to a live D3D9 resource; copying it would alias two objects onto
    // the same GPU buffer, and whichever gets destroyed first frees it out from under the other.
    D3DVertexBuffer(const D3DVertexBuffer&) = delete;
    D3DVertexBuffer& operator=(const D3DVertexBuffer&) = delete;
    D3DVertexBuffer(D3DVertexBuffer&& other) noexcept { *this = std::move(other); }
    D3DVertexBuffer& operator=(D3DVertexBuffer&& other) noexcept
    {
        if (this == &other) return *this;
        buffer = other.buffer;
        buffer_byte_size = other.buffer_byte_size;
        type = other.type;
        count = other.count;
        initialized = other.initialized;
        dirty = other.dirty;
        vertices = std::move(other.vertices);
        other.buffer = nullptr;
        other.buffer_byte_size = 0;
        other.count = 0;
        other.initialized = false;
        return *this;
    }

    virtual void Invalidate();
    virtual void Render(IDirect3DDevice9* device);
    virtual void Terminate();
    virtual void Initialize(IDirect3DDevice9* device); // no longer pure

    virtual void reserve(size_t n) { vertices.reserve(n); }
    virtual void clear()
    {
        vertices.clear();
        dirty = true;
    }
    bool empty() const { return vertices.empty(); }
    virtual void push_back(const D3DVertexBuffer& other)
    {
        vertices.insert(vertices.end(), other.vertices.begin(), other.vertices.end());
        dirty = true;
    }

protected:
    void UploadVertices(IDirect3DDevice9* device); // the memcpy logic

    IDirect3DVertexBuffer9* buffer = nullptr;
    size_t buffer_byte_size = 0;
    D3DPRIMITIVETYPE type = D3DPT_TRIANGLELIST;
    unsigned long count = 0;
    bool initialized = false;
    bool dirty = true;
    std::vector<D3DVertex> vertices;
};

class D3DTriangleBuffer : public D3DVertexBuffer {
public:
    using D3DVertexBuffer::push_back; // bring base overload into scope
    template <size_t N>
    void push_back(const D3DShape<N>& shape)
    {
        for (const auto& tri : shape.t) {
            vertices.insert(vertices.end(), tri.v, tri.v + 3);
        }
        dirty = true;
    }
    void push_back(const D3DTriangle& tri)
    {
        vertices.insert(vertices.end(), tri.v, tri.v + 3);
        dirty = true;
    }

    void reserve(size_t n) override { vertices.reserve(n * 3); }

    void Initialize(IDirect3DDevice9* device) override;
};

class D3DTeardrop : public D3DVertexBuffer {
public:
    D3DTeardrop(const D3DVec2f& pos = {}, float radius = 10.f, float rotation = 0.f, DWORD color = 0xffffffff, DWORD center_color = 0x99999999);

    void SetColor(DWORD c);
    void SetCenterColor(DWORD c);
    void SetPosition(const D3DVec2f& pos);
    void RebuildRim();
    void SetRotation(float rotation);
    void SetRadius(float r);

private:
    float cos_r = 1.f;
    float sin_r = 0.f;
    float radius = 1.f;
};

struct D3DCircle : public D3DTriangleBuffer {
    D3DCircle() = default;
    D3DCircle(const D3DVec2f& center, float radius, float thickness, DWORD color, int segment_count = 64);
};
class D3DFillCircle : public D3DTriangleBuffer {
public:
    D3DFillCircle() = default;
    D3DFillCircle(const D3DVec2f& center, float radius = 10.f, DWORD color = 0x99999999, DWORD center_color = 0xffffffff, int segments = 64);

    void SetColor(DWORD c);
    void SetCenterColor(DWORD c);
    void SetRadius(float r);
};
struct D3DStateGuard {
    explicit D3DStateGuard(IDirect3DDevice9* dev);
    ~D3DStateGuard();

    D3DStateGuard(const D3DStateGuard&) = delete;
    D3DStateGuard& operator=(const D3DStateGuard&) = delete;

private:
    IDirect3DDevice9* device;
    DWORD render_states[35]{};
    DWORD texture_stage_states[2][6]{};
    DWORD sampler_states[4]{};
    D3DMATRIX world{}, view{}, projection{};
    // Registers the toolbox overwrites: VS c0-c11 (compositor view/proj matrices + per-module params),
    // PS c0-c3 (fog/colour params) and PS b0 (dotted-line flag).
    float vertex_shader_constants[12 * 4]{};
    float pixel_shader_constants[4 * 4]{};
    BOOL pixel_shader_bool = FALSE;
    IDirect3DBaseTexture9* texture = nullptr;
    IDirect3DVertexShader9* vertex_shader = nullptr;
    IDirect3DPixelShader9* pixel_shader = nullptr;
    IDirect3DVertexDeclaration9* vertex_declaration = nullptr;
    IDirect3DIndexBuffer9* indices = nullptr;
    IDirect3DVertexBuffer9* stream0 = nullptr;
    UINT stream0_offset = 0, stream0_stride = 0;
    DWORD fvf = 0;
    D3DVIEWPORT9 viewport{};
    RECT scissor{};
};

D3DMATRIX MakeOrthoProjection(float w, float h);

class D3DLineCircle : public D3DVertexBuffer {
public:
    D3DLineCircle(float radius = 10.f, DWORD color = 0xffffffff, int segments = 64);

    void SetColor(DWORD c);
    void SetRadius(float r);
};
