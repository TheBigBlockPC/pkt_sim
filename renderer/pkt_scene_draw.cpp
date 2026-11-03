#include "pkt_scene_draw.h"
#include <algorithm>
#include <limits>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <stdexcept>

namespace pkt {
namespace {
constexpr const char* vertex_shader = R"GLSL(#version 330 core
layout(location=0) in vec4 aPosition;
layout(location=1) in vec3 aNormal;
layout(location=2) in vec4 aColor;
layout(location=3) in vec2 aUV;
uniform mat4 uMVP;
uniform mat4 uModelView;
uniform mat3 uNormal;
uniform bool uClipSpace;
out vec3 eyePosition;
out vec3 eyeNormal;
out vec4 color;
out vec2 uv;
void main() {
    gl_Position = uClipSpace ? aPosition : uMVP * aPosition;
    eyePosition = (uModelView * aPosition).xyz;
    eyeNormal = uNormal * aNormal;
    color = aColor;
    uv = aUV;
}
)GLSL";

constexpr const char* fragment_shader = R"GLSL(#version 330 core
in vec3 eyePosition;
in vec3 eyeNormal;
in vec4 color;
in vec2 uv;
uniform sampler2D uTexture;
uniform bool uTextured;
uniform bool uLit;
uniform vec3 uLightDirection;
out vec4 fragment;
void main() {
    vec4 base = color;
    if (uTextured) base *= texture(uTexture, uv);
    if (uLit) {
        // World-space directional key light, evaluated per fragment in eye
        // space. The inverse-transpose normal matrix handles nonuniform scale.
        vec3 n = normalize(eyeNormal);
        vec3 l = normalize(uLightDirection);
        vec3 v = normalize(-eyePosition);
        float diffuse = max(dot(n, l), 0.0);
        float specular = diffuse > 0.0
            ? pow(max(dot(n, normalize(l + v)), 0.0), 32.0) : 0.0;
        base.rgb = base.rgb * (vec3(0.35, 0.38, 0.44)
            + vec3(0.85, 0.84, 0.80) * diffuse) + vec3(0.18) * specular;
    }
    fragment = base;
}
)GLSL";

GLuint compile(GLenum type,const char* source) {
    GLuint shader=glCreateShader(type);
    glShaderSource(shader,1,&source,nullptr);
    glCompileShader(shader);
    GLint ok=0;glGetShaderiv(shader,GL_COMPILE_STATUS,&ok);
    if(ok)return shader;
    GLint length=0;glGetShaderiv(shader,GL_INFO_LOG_LENGTH,&length);
    std::vector<char> log(std::max(1,length));
    glGetShaderInfoLog(shader,GLsizei(log.size()),nullptr,log.data());
    std::fprintf(stderr,"OpenGL 3.3 %s shader: %s\n",type==GL_VERTEX_SHADER?"vertex":"fragment",log.data());
    glDeleteShader(shader);return 0;
}

std::array<float,16> floats(const Mat4& matrix) {
    std::array<float,16> result;
    std::transform(matrix.v.begin(),matrix.v.end(),result.begin(),[](double x){return float(x);});
    return result;
}
std::array<float,4> transformed(const Mat4& matrix,const std::array<float,4>& point) {
    std::array<float,4> result{};
    for(int r=0;r<4;++r)for(int c=0;c<4;++c)result[r]+=float(matrix.v[c*4+r]*point[c]);
    return result;
}
std::array<float,9> normal_matrix(const Mat4& m) {
    // Cofactors are the columns of inverse-transpose(mat3(modelView)).
    auto& a=m.v;
    double x=a[5]*a[10]-a[6]*a[9],y=a[6]*a[8]-a[4]*a[10],z=a[4]*a[9]-a[5]*a[8];
    double determinant=a[0]*x+a[1]*y+a[2]*z;
    if(std::abs(determinant)<1e-20)return {1,0,0,0,1,0,0,0,1};
    return {float(x/determinant),float(y/determinant),float(z/determinant),
        float((a[9]*a[2]-a[10]*a[1])/determinant),float((a[10]*a[0]-a[8]*a[2])/determinant),float((a[8]*a[1]-a[9]*a[0])/determinant),
        float((a[1]*a[6]-a[2]*a[5])/determinant),float((a[2]*a[4]-a[0]*a[6])/determinant),float((a[0]*a[5]-a[1]*a[4])/determinant)};
}
}

Mat4 Mat4::operator*(const Mat4& other) const {
    Mat4 result;result.v.fill(0);
    for(int c=0;c<4;++c)for(int r=0;r<4;++r)for(int k=0;k<4;++k)result.v[c*4+r]+=v[k*4+r]*other.v[c*4+k];
    return result;
}
Mat4 Mat4::ortho(double left,double right,double bottom,double top,double near_plane,double far_plane) {
    Mat4 m;m.v={2/(right-left),0,0,0, 0,2/(top-bottom),0,0, 0,0,-2/(far_plane-near_plane),0,
        -(right+left)/(right-left),-(top+bottom)/(top-bottom),-(far_plane+near_plane)/(far_plane-near_plane),1};return m;
}
Mat4 Mat4::frustum(double left,double right,double bottom,double top,double near_plane,double far_plane) {
    Mat4 m;m.v={2*near_plane/(right-left),0,0,0, 0,2*near_plane/(top-bottom),0,0,
        (right+left)/(right-left),(top+bottom)/(top-bottom),-(far_plane+near_plane)/(far_plane-near_plane),-1,
        0,0,-2*far_plane*near_plane/(far_plane-near_plane),0};return m;
}

bool SceneDraw::init() {
    GLuint vs=compile(GL_VERTEX_SHADER,vertex_shader),fs=compile(GL_FRAGMENT_SHADER,fragment_shader);
    if(!vs || !fs){if(vs)glDeleteShader(vs);if(fs)glDeleteShader(fs);return false;}
    program_=glCreateProgram();glAttachShader(program_,vs);glAttachShader(program_,fs);glLinkProgram(program_);
    glDeleteShader(vs);glDeleteShader(fs);
    GLint linked=0;glGetProgramiv(program_,GL_LINK_STATUS,&linked);
    if(!linked) {
        GLint length=0;glGetProgramiv(program_,GL_INFO_LOG_LENGTH,&length);
        std::vector<char> log(std::max(1,length));glGetProgramInfoLog(program_,GLsizei(log.size()),nullptr,log.data());
        std::fprintf(stderr,"OpenGL 3.3 shader link: %s\n",log.data());shutdown();return false;
    }
    mvp_location_=glGetUniformLocation(program_,"uMVP");
    model_view_location_=glGetUniformLocation(program_,"uModelView");
    normal_location_=glGetUniformLocation(program_,"uNormal");
    clip_location_=glGetUniformLocation(program_,"uClipSpace");
    lit_location_=glGetUniformLocation(program_,"uLit");
    textured_location_=glGetUniformLocation(program_,"uTextured");
    light_location_=glGetUniformLocation(program_,"uLightDirection");
    glUseProgram(program_);glUniform1i(glGetUniformLocation(program_,"uTexture"),0);
    glGenVertexArrays(1,&vao_);glGenBuffers(1,&vbo_);
    glBindVertexArray(vao_);glBindBuffer(GL_ARRAY_BUFFER,vbo_);
    vertex_layout();
    finish();return true;
}
void SceneDraw::vertex_layout() {
    const GLint sizes[]={4,3,4,2};
    const size_t offsets[]={offsetof(Vertex,position),offsetof(Vertex,normal),offsetof(Vertex,color),offsetof(Vertex,uv)};
    for(GLuint i=0;i<4;++i){glEnableVertexAttribArray(i);glVertexAttribPointer(i,sizes[i],GL_FLOAT,GL_FALSE,sizeof(Vertex),reinterpret_cast<void*>(offsets[i]));}
}
void SceneDraw::shutdown() {
    while(!meshes_.empty())delete_mesh(meshes_.begin()->first);
    if(vbo_)glDeleteBuffers(1,&vbo_);
    if(vao_)glDeleteVertexArrays(1,&vao_);
    if(program_)glDeleteProgram(program_);
    vbo_=vao_=program_=0;vertices_.clear();triangles_.clear();models_.clear();
}
void SceneDraw::start(const Mat4& projection,const Mat4& view) {
    projection_=projection;view_=view;model_={};models_.clear();
    texture_=0;lit_=false;current_={};line_width_=point_size_=1;
}
void SceneDraw::finish() {
    glBindVertexArray(0);glBindBuffer(GL_ARRAY_BUFFER,0);glUseProgram(0);
}
void SceneDraw::push_model(){models_.push_back(model_);}
void SceneDraw::pop_model(){if(!models_.empty()){model_=models_.back();models_.pop_back();}}
void SceneDraw::multiply_model(const Mat4& matrix){model_=model_*matrix;}
void SceneDraw::translate(double x,double y,double z){Mat4 m;m.v[12]=x;m.v[13]=y;m.v[14]=z;multiply_model(m);}
void SceneDraw::scale(double x,double y,double z){Mat4 m;m.v[0]=x;m.v[5]=y;m.v[10]=z;multiply_model(m);}
void SceneDraw::rotate(double degrees,double x,double y,double z) {
    double length=std::sqrt(x*x+y*y+z*z);if(length<1e-12)return;
    x/=length;y/=length;z/=length;double angle=degrees*.0174532925199433,c=std::cos(angle),s=std::sin(angle),t=1-c;
    Mat4 m;m.v={t*x*x+c,t*x*y+s*z,t*x*z-s*y,0, t*x*y-s*z,t*y*y+c,t*y*z+s*x,0,
        t*x*z+s*y,t*y*z-s*x,t*z*z+c,0, 0,0,0,1};multiply_model(m);
}
void SceneDraw::mesh(Primitive primitive){primitive_=primitive;vertices_.clear();}
void SceneDraw::vertex(double x,double y,double z){auto v=current_;v.position={float(x),float(y),float(z),1};vertices_.push_back(v);}

void SceneDraw::line(Vertex a,Vertex b,const Mat4& mvp,const GLint* viewport) {
    a.position=transformed(mvp,a.position);b.position=transformed(mvp,b.position);
    auto interpolate=[](const Vertex& from,const Vertex& to,float t) {
        Vertex v=from;
        for(int i=0;i<4;++i){v.position[i]+=t*(to.position[i]-from.position[i]);v.color[i]+=t*(to.color[i]-from.color[i]);}
        for(int i=0;i<2;++i)v.uv[i]+=t*(to.uv[i]-from.uv[i]);
        return v;
    };
    // Clip in homogeneous coordinates before dividing by w. In particular,
    // a cable crossing the near plane must not expand across the whole screen.
    for(int axis=0;axis<3;++axis)for(float sign:{-1.f,1.f}) {
        float da=a.position[3]+sign*a.position[axis],db=b.position[3]+sign*b.position[axis];
        if(da<0 && db<0)return;
        if(da<0)a=interpolate(a,b,da/(da-db));
        else if(db<0)b=interpolate(a,b,da/(da-db));
    }
    if(a.position[3]<=1e-8f || b.position[3]<=1e-8f)return;
    float dx=(b.position[0]/b.position[3]-a.position[0]/a.position[3])*viewport[2];
    float dy=(b.position[1]/b.position[3]-a.position[1]/a.position[3])*viewport[3];
    float length=std::hypot(dx,dy);if(length<1e-6f)return;
    float ox=-dy/length*line_width_/viewport[2],oy=dx/length*line_width_/viewport[3];
    Vertex ap=a,am=a,bp=b,bm=b;
    ap.position[0]+=ox*a.position[3];ap.position[1]+=oy*a.position[3];
    am.position[0]-=ox*a.position[3];am.position[1]-=oy*a.position[3];
    bp.position[0]+=ox*b.position[3];bp.position[1]+=oy*b.position[3];
    bm.position[0]-=ox*b.position[3];bm.position[1]-=oy*b.position[3];
    triangles_.insert(triangles_.end(),{ap,am,bm,ap,bm,bp});
}

void SceneDraw::apply_state(bool clip_space) {
    glUseProgram(program_);
    const auto model_view=view_*model_,mvp=projection_*model_view;
    auto mvp_float=floats(mvp),mv_float=floats(model_view);auto normals=normal_matrix(model_view);
    glUniformMatrix4fv(mvp_location_,1,GL_FALSE,mvp_float.data());
    glUniformMatrix4fv(model_view_location_,1,GL_FALSE,mv_float.data());
    glUniformMatrix3fv(normal_location_,1,GL_FALSE,normals.data());
    glUniform1i(clip_location_,clip_space);glUniform1i(lit_location_,lit_ && !clip_space);
    glUniform1i(textured_location_,texture_!=0);
    // Rotate the world light into eye space without the camera translation.
    auto light=transformed(view_,{-.5f,-.7f,1.5f,0});
    glUniform3f(light_location_,light[0],light[1],light[2]);
    glActiveTexture(GL_TEXTURE0);glBindTexture(GL_TEXTURE_2D,texture_);
}
SceneDraw::MeshHandle SceneDraw::upload_mesh(const std::vector<Vertex>& vertices) {
    if(vertices.empty())return 0;
    const size_t batch=std::min(size_t(std::numeric_limits<GLsizei>::max()),size_t(std::numeric_limits<GLsizeiptr>::max())/sizeof(Vertex))/3*3;
    MeshHandle handle=next_mesh_++;auto& batches=meshes_[handle];
    try {
        for(size_t at=0;at<vertices.size();) {
            size_t count=std::min(batch,vertices.size()-at);batches.push_back({});auto& b=batches.back();b.count=GLsizei(count);
            glGenVertexArrays(1,&b.vao);glGenBuffers(1,&b.vbo);
            glBindVertexArray(b.vao);glBindBuffer(GL_ARRAY_BUFFER,b.vbo);
            glBufferData(GL_ARRAY_BUFFER,GLsizeiptr(count*sizeof(Vertex)),vertices.data()+at,GL_STATIC_DRAW);vertex_layout();
            if(!b.vao || !b.vbo || glGetError()!=GL_NO_ERROR)throw std::runtime_error("Cannot allocate GPU memory for imported mesh");
            at+=count;
        }
    }catch(...){delete_mesh(handle);throw;}
    return handle;
}
void SceneDraw::draw_mesh(MeshHandle mesh) {
    auto it=meshes_.find(mesh);if(it==meshes_.end())return;
    apply_state(false);
    for(const auto& b:it->second){glBindVertexArray(b.vao);glDrawArrays(GL_TRIANGLES,0,b.count);}
}
void SceneDraw::delete_mesh(MeshHandle mesh) {
    auto it=meshes_.find(mesh);if(it==meshes_.end())return;
    for(const auto& b:it->second){if(b.vbo)glDeleteBuffers(1,&b.vbo);if(b.vao)glDeleteVertexArrays(1,&b.vao);}
    meshes_.erase(it);
}

void SceneDraw::submit() {
    if(vertices_.empty())return;
    const auto model_view=view_*model_,mvp=projection_*model_view;
    triangles_.clear();
    auto triangle=[&](size_t a,size_t b,size_t c){triangles_.insert(triangles_.end(),{vertices_[a],vertices_[b],vertices_[c]});};
    const size_t n=vertices_.size();bool clip_space=false;
    switch(primitive_) {
    case Primitive::Triangles: triangles_=vertices_;break;
    case Primitive::Quads: for(size_t i=0;i+3<n;i+=4){triangle(i,i+1,i+2);triangle(i,i+2,i+3);}break;
    case Primitive::QuadStrip: for(size_t i=0;i+3<n;i+=2){triangle(i,i+1,i+3);triangle(i,i+3,i+2);}break;
    case Primitive::TriangleFan: for(size_t i=1;i+1<n;++i)triangle(0,i,i+1);break;
    default: {
        clip_space=true;GLint viewport[4];glGetIntegerv(GL_VIEWPORT,viewport);
        if(viewport[2]<=0 || viewport[3]<=0)return;
        if(primitive_==Primitive::Points) {
            for(auto v:vertices_) {
                v.position=transformed(mvp,v.position);auto p=v.position;
                if(p[3]<=1e-8f || p[2]<-p[3] || p[2]>p[3])continue;
                auto a=v,b=v,c=v,d=v;float x=point_size_/viewport[2]*p[3],y=point_size_/viewport[3]*p[3];
                a.position[0]-=x;a.position[1]-=y;b.position[0]+=x;b.position[1]-=y;
                c.position[0]+=x;c.position[1]+=y;d.position[0]-=x;d.position[1]+=y;
                triangles_.insert(triangles_.end(),{a,b,c,a,c,d});
            }
        }else {
            const size_t step=primitive_==Primitive::Lines?2:1;
            for(size_t i=0;i+1<n;i+=step)line(vertices_[i],vertices_[i+1],mvp,viewport);
            if(primitive_==Primitive::LineLoop && n>1)line(vertices_.back(),vertices_.front(),mvp,viewport);
        }
        break;
    }
    }
    if(triangles_.empty())return;
    apply_state(clip_space);glBindVertexArray(vao_);glBindBuffer(GL_ARRAY_BUFFER,vbo_);
    // Batch only at the GL API's integer boundaries; do not truncate large meshes.
    const size_t batch=std::min(size_t(std::numeric_limits<GLsizei>::max()),size_t(std::numeric_limits<GLsizeiptr>::max())/sizeof(Vertex))/3*3;
    for(size_t at=0;at<triangles_.size();) {
        size_t count=std::min(batch,triangles_.size()-at);
        glBufferData(GL_ARRAY_BUFFER,GLsizeiptr(count*sizeof(Vertex)),triangles_.data()+at,GL_STREAM_DRAW);
        glDrawArrays(GL_TRIANGLES,0,GLsizei(count));at+=count;
    }
}
}
