#include "Renderer.h"
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QOpenGLFunctions>
#include <QOpenGLFramebufferObject>
#include <QOpenGLShaderProgram>
#include <QOpenGLTexture>
#include <QOpenGLVertexArrayObject>
#include <QScopeGuard>
#include <cmath>

namespace ws::models {
namespace {
#include "modelLighting.inc"
constexpr auto vertex=R"(#version 330
layout(location=0) in vec3 position;
layout(location=1) in vec3 normal;
layout(location=2) in vec2 coord;
uniform mat4 viewProj;
out vec3 world,norm;
out vec2 uv;
void main() {
    gl_Position=viewProj*vec4(position,1);
    world=position; norm=normal; uv=coord;
})";
constexpr auto fragment=R"(#version 330
in vec3 world,norm;
in vec2 uv;
out vec4 color;
uniform vec3 light,eye;
uniform vec4 base;
uniform sampler2D tex;
uniform int mode;
void main() {
    if (mode==2) {color=base;return;}
    vec3 n=normalize(norm)*(gl_FrontFacing?1.0:-1.0);
    vec3 v=normalize(eye-world);
    float spec=pow(max(dot(n,normalize(light+v)),0.0),48.0)*0.14;
    vec3 albedo=mode==1?texture(tex,vec2(uv.x,1-uv.y)).rgb:base.rgb;
    color=vec4(albedo*(0.30+0.60*max(dot(n,light),0.0)+0.16*max(dot(n,v),0.0))+spec,base.a);
})";
struct Part { GLuint vertex=0,index=0; };
using UINT=unsigned;
struct LineVertex {float x,y,z;};
}

struct Renderer::Impl:QOpenGLFunctions {
    QOpenGLContext context;
    QOffscreenSurface surface;
    QOpenGLShaderProgram program;
    QOpenGLVertexArrayObject vao;
    std::vector<Part> buffers;
    std::vector<std::unique_ptr<QOpenGLTexture>> images;
    ScenePtr scene;
    GLuint linesBuffer=0;
    UINT gridCount=0;
    QString error;
    bool initialize()
    {
        if (context.isValid() && program.isLinked()) return context.makeCurrent(&surface);
        QSurfaceFormat format;
        format.setVersion(3,3);
        format.setProfile(QSurfaceFormat::CoreProfile);
        context.setFormat(format);
        if (!context.create()) return false;
        surface.setFormat(context.format());
        surface.create();
        if (!context.makeCurrent(&surface)) return false;
        initializeOpenGLFunctions();
        return vao.create() && program.addShaderFromSourceCode(QOpenGLShader::Vertex,vertex) &&
            program.addShaderFromSourceCode(QOpenGLShader::Fragment,fragment) && program.link();
    }
    void clear()
    {
        for (auto& part:buffers) {
            glDeleteBuffers(1,&part.vertex);
            glDeleteBuffers(1,&part.index);
        }
        if (linesBuffer) glDeleteBuffers(1,&linesBuffer);
        linesBuffer=0;images.clear();buffers.clear();scene.reset();
    }
    ~Impl()
    {
        if (context.isValid() && context.makeCurrent(&surface)) {
            clear();vao.destroy();program.removeAllShaders();context.doneCurrent();
        }
    }
    GLuint upload(GLenum target,const auto& values)
    {
        GLuint id;
        glGenBuffers(1,&id);
        glBindBuffer(target,id);
        glBufferData(target,values.size()*sizeof(values.front()),values.data(),GL_STATIC_DRAW);
        return id;
    }
    void setScene(const ScenePtr& value)
    {
        clear();
        scene=value;
        for (const auto& part:scene->parts)
            buffers.push_back({upload(GL_ARRAY_BUFFER,part.vertices),upload(GL_ELEMENT_ARRAY_BUFFER,part.indices)});
        for (const auto& image:scene->textures)
            images.push_back(std::make_unique<QOpenGLTexture>(image));
        const auto& model=*scene;
#include "modelGrid.inc"
        linesBuffer=upload(GL_ARRAY_BUFFER,vertices);
    }
    QImage paint(const ScenePtr& value,const Camera& camera,const QSize& pixels,const RenderOptions& options)
    {
        QOpenGLFramebufferObjectFormat format;
        format.setAttachment(QOpenGLFramebufferObject::CombinedDepthStencil);
        format.setSamples(4);
        QOpenGLFramebufferObject frame(pixels,format);
        if (!frame.isValid() || !frame.bind() || !program.bind()) return {};
        QOpenGLVertexArrayObject::Binder bind(&vao);
        if (value!=scene) setScene(value);
        auto bg=options.background;
        const bool dark=luminance(bg)<0.5;
        glViewport(0,0,pixels.width(),pixels.height());
        glClearColor(bg.redF(),bg.greenF(),bg.blueF(),1);
        glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
        glEnable(GL_DEPTH_TEST);
        glEnable(GL_MULTISAMPLE);
        glEnable(GL_BLEND);
        glBlendFuncSeparate(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA,GL_ZERO,GL_ONE);
        program.setUniformValue("viewProj",camera.projection(float(pixels.width())/pixels.height())*camera.view());
#include "modelLight.inc"
        program.setUniformValue("light",light);
        program.setUniformValue("eye",eye);
        program.setUniformValue("tex",0);
        for (int i=0;i<3;i++) glEnableVertexAttribArray(i);
        auto polygonMode=reinterpret_cast<void(*)(GLenum,GLenum)>(context.getProcAddress("glPolygonMode"));
        if (options.wireframe && polygonMode) polygonMode(GL_FRONT_AND_BACK,GL_LINE);
        for (int transparent=0;transparent<2;transparent++) {
            glDepthMask(!transparent);
            for (size_t i=0;i<scene->parts.size();i++) {
                glBindBuffer(GL_ARRAY_BUFFER,buffers[i].vertex);
                glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,buffers[i].index);
                glVertexAttribPointer(0,3,GL_FLOAT,false,sizeof(Vertex),nullptr);
                glVertexAttribPointer(1,3,GL_FLOAT,false,sizeof(Vertex),reinterpret_cast<void*>(offsetof(Vertex,normal)));
                glVertexAttribPointer(2,2,GL_FLOAT,false,sizeof(Vertex),reinterpret_cast<void*>(offsetof(Vertex,uv)));
                for (const auto& sub:scene->parts[i].submeshes) {
                    auto m=size_t(sub.material)<scene->materials.size()?scene->materials[sub.material]:Material{};
                    if (transparent!=(!options.wireframe && m.opacity<1)) continue;
                    auto base=QVector4D(m.baseColor,m.opacity);
                    if (options.wireframe) base=dark ? QVector4D(.82,.84,.88,1):QVector4D(.16,.17,.2,1);
                    bool texture=options.textures && size_t(m.texture)<images.size();
                    if (texture) images[m.texture]->bind();
                    program.setUniformValue("mode",options.wireframe?2:int(texture));
                    program.setUniformValue("base",base);
                    glDrawElements(GL_TRIANGLES,sub.indexCount,GL_UNSIGNED_INT,reinterpret_cast<void*>(size_t(sub.firstIndex)*4));
                }
            }
        }
        glDepthMask(true);
        if (options.wireframe && polygonMode) polygonMode(GL_FRONT_AND_BACK,GL_FILL);
        glDisableVertexAttribArray(1);
        glDisableVertexAttribArray(2);
        glBindBuffer(GL_ARRAY_BUFFER,linesBuffer);
        glVertexAttribPointer(0,3,GL_FLOAT,false,sizeof(LineVertex),nullptr);
        program.setUniformValue("mode",2);
        if (options.grid) {
            program.setUniformValue("base",dark?QVector4D(1,1,1,.14):QVector4D(0,0,0,.16));
            glDrawArrays(GL_LINES,0,gridCount);
        }
        if (options.axes) {
#include "modelAxes.inc"
            for (int i=0;i<3;i++) {
                program.setUniformValue("base",axisColors[i]);
                glDrawArrays(GL_LINES,gridCount+i*2,2);
            }
        }
        program.release();
        return frame.toImage();
    }
};
Renderer::Renderer()=default;
Renderer::~Renderer()=default;
void Renderer::release(){m_impl.reset();}
QString Renderer::lastError()const{return m_impl?m_impl->error:QString();}
QImage Renderer::render(const ScenePtr& scene,const Camera& camera,const QSize& pixels,const RenderOptions& options)
{
    if (!scene || pixels.isEmpty()) return {};
    if (!m_impl) m_impl=std::make_unique<Impl>();
    if (!m_impl->initialize()) {
        m_impl->error=QObject::tr("无法创建 OpenGL 3.3 上下文，请检查 Mesa 驱动。")+m_impl->program.log();
        return {};
    }
    auto done=qScopeGuard([&]{m_impl->context.doneCurrent();});
    auto frame=m_impl->paint(scene,camera,pixels,options);
    m_impl->error=frame.isNull()?QObject::tr("无法创建渲染缓冲区，请缩小窗口。"):QString();
    return frame;
}
}
