// CPU mesh construction and explicit transforms; GPU rendering is exclusively
// OpenGL 3.3 Core (VAO, static/streaming VBOs, GLSL 330). No compatibility API is used.
#pragma once
#include "pkt_gl.h"
#include <array>
#include <cstdint>
#include <map>
#include <vector>

namespace pkt {
struct Mat4 {
    std::array<double,16> v{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    static Mat4 ortho(double left,double right,double bottom,double top,double near_plane,double far_plane);
    static Mat4 frustum(double left,double right,double bottom,double top,double near_plane,double far_plane);
    Mat4 operator*(const Mat4& other) const;
};

enum class Primitive { Triangles, Quads, QuadStrip, TriangleFan, Lines, LineStrip, LineLoop, Points };

class SceneDraw {
public:
    SceneDraw() = default;
    SceneDraw(const SceneDraw&) = delete;
    SceneDraw& operator=(const SceneDraw&) = delete;
    // Destroy GPU resources before destroying the context.
    bool init();
    void shutdown();
    void start(const Mat4& projection,const Mat4& view = {});
    void finish();
    void push_model();
    void pop_model();
    void multiply_model(const Mat4& matrix);
    void translate(double x,double y,double z);
    void rotate(double degrees,double x,double y,double z);
    void scale(double x,double y,double z);
    void texture(GLuint id) { texture_ = id; }
    void lighting(bool enabled) { lit_ = enabled; }
    void color(float r,float g,float b,float a=1) { current_.color={r,g,b,a}; }
    void color(const float* rgb) { color(rgb[0],rgb[1],rgb[2]); }
    void normal(double x,double y,double z) { current_.normal={float(x),float(y),float(z)}; }
    void uv(double u,double v) { current_.uv={float(u),float(v)}; }
    void line_width(float width) { line_width_ = width; }
    void point_size(float size) { point_size_ = size; }
    // Assemble CPU geometry; quads/fans/lines are triangulated before upload.
    // Each submit completes before external depth/scissor state changes.
    void mesh(Primitive primitive);
    void vertex(double x,double y,double z=0);
    void submit();
    // Packed GPU format, also used for immutable imported meshes.
    struct Vertex {
        std::array<float,4> position{0,0,0,1};
        std::array<float,3> normal{0,0,1};
        std::array<float,4> color{1,1,1,1};
        std::array<float,2> uv{0,0};
    };
    using MeshHandle=uint64_t;
    MeshHandle upload_mesh(const std::vector<Vertex>& vertices);
    void draw_mesh(MeshHandle mesh);
    void delete_mesh(MeshHandle mesh);
private:
    struct MeshBatch {GLuint vao=0,vbo=0;GLsizei count=0;};
    std::map<MeshHandle,std::vector<MeshBatch>> meshes_;
    MeshHandle next_mesh_=1;
    void vertex_layout();
    void apply_state(bool clip_space);
    void line(Vertex a,Vertex b,const Mat4& mvp,const GLint* viewport);
    GLuint program_=0,vao_=0,vbo_=0,texture_=0;
    GLint mvp_location_=-1,model_view_location_=-1,normal_location_=-1;
    GLint clip_location_=-1,lit_location_=-1,textured_location_=-1,light_location_=-1;
    Mat4 projection_,view_,model_;
    std::vector<Mat4> models_;
    Vertex current_;
    std::vector<Vertex> vertices_,triangles_;
    Primitive primitive_=Primitive::Triangles;
    bool lit_=false;
    float line_width_=1,point_size_=1;
};
}
