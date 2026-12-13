module;
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <future>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#include "openxmb/xmb/background.hpp"
#include "../localization/ui_literal_text.hpp"
export module openxmb.app:xmb_presentation;
import auroreengine;
import glm;
import openxmb.config;
import openxmb.utils;
import openxmb.xmb.firmware_glass_icon_renderer;
export namespace app {
// One contained design space for every XMB scene. Text uses baseline anchors.
struct xmb_canvas {
    auroreengine::gui_renderer& renderer;
    float scale, ox, oy;
    explicit xmb_canvas(auroreengine::gui_renderer& r):renderer(r) {
        scale=std::min(r.frame_size.width/1920.0f,r.frame_size.height/1080.0f);
        ox=(r.frame_size.width-1920.0f*scale)*0.5f;oy=(r.frame_size.height-1080.0f*scale)*0.5f;
    }
    void text(std::string_view text,float x,float baseline,float size=28,glm::vec4 color=glm::vec4(1),float glow=0,bool centered=false) const {
        renderer.draw_text_pixels(text,ox+x*scale,oy+baseline*scale,size*scale*config::CONFIG.textScale,color,0.98f,glow,centered);
    }
    template<class Character, std::size_t N>
        requires std::is_same_v<Character, const char>
    void text(Character (&literal)[N],float x,float baseline,float size=28,glm::vec4 color=glm::vec4(1),float glow=0,bool centered=false) const {
        const auto localized=detail::localize_ui_literal(literal);
        text(std::string_view(localized),x,baseline,size,color,glow,centered);
    }
    // The visible frame in canvas units. Content lives in the centred
    // 1920x1080 safe area; on 16:10, 4:3 or ultrawide screens the frame
    // reaches past it on two sides.
    [[nodiscard]] float left() const {return -ox/scale;}
    [[nodiscard]] float top() const {return -oy/scale;}
    [[nodiscard]] float right() const {return 1920.0f+ox/scale;}
    [[nodiscard]] float bottom() const {return 1080.0f+oy/scale;}
    // A square-cornered rect spanning the whole safe area along one axis is
    // a full-bleed element (a shade, a bar, a divider line): it spans the
    // whole screen on that axis, and an edge it touches on the other axis
    // follows the screen edge, so nothing stops short on other aspect ratios.
    void bleed(float& x,float& y,float& w,float& h) const {
        const bool across=x<=0.0f&&x+w>=1920.0f,down=y<=0.0f&&y+h>=1080.0f;
        if(across||down) {
            if(x<=0.0f){w+=x-left();x=left();}
            if(x+w>=1920.0f)w=right()-x;
            if(y<=0.0f){h+=y-top();y=top();}
            if(y+h>=1080.0f)h=bottom()-y;
        }
    }
    void rect(float x,float y,float w,float h,glm::vec4 color,float radius=0) const {
        if(radius<=0)bleed(x,y,w,h);
        auroreengine::simple_params parameters{};
        if(radius>0&&h>0) {parameters.aspect_ratio=w/h;parameters.border_radius.fill(std::min(radius/h,0.5f));}
        renderer.draw_rect({(ox+x*scale)/renderer.frame_size.width,(oy+y*scale)/renderer.frame_size.height},
            {w*scale/renderer.frame_size.width,h*scale/renderer.frame_size.height},color,parameters);
    }
    // Antialiased rounded rectangle. With a falloff its alpha is full along
    // the edge and decays inwards towards fill (a rim with an inner glow).
    void shape(float x,float y,float w,float h,glm::vec4 color,float radius,float falloff=0,float fill=1) const {
        auroreengine::simple_params parameters{};
        parameters.radius_px=std::max(radius*scale,0.001f);parameters.edge_falloff_px=falloff*scale;parameters.edge_fill=fill;
        parameters.size_px={w*scale,h*scale};
        renderer.draw_rect({(ox+x*scale)/renderer.frame_size.width,(oy+y*scale)/renderer.frame_size.height},
            {w*scale/renderer.frame_size.width,h*scale/renderer.frame_size.height},color,parameters);
    }
    // Soft outer glow (halo or shadow) around a rounded rectangle: alpha is
    // inner*color.a inside it and decays by e every falloff units outside.
    void glow(float x,float y,float w,float h,glm::vec4 color,float radius,float falloff,float inner=1) const {
        const float spread=falloff*4.5f;
        auroreengine::simple_params parameters{};
        parameters.radius_px=std::max(radius*scale,0.001f);parameters.edge_falloff_px=-falloff*scale;parameters.edge_fill=inner;
        parameters.size_px={(w+2*spread)*scale,(h+2*spread)*scale};parameters.inset_px=spread*scale;
        renderer.draw_rect({(ox+(x-spread)*scale)/renderer.frame_size.width,(oy+(y-spread)*scale)/renderer.frame_size.height},
            {(w+2*spread)*scale/renderer.frame_size.width,(h+2*spread)*scale/renderer.frame_size.height},color,parameters);
    }
    // One rounded shape filled with a vertical gradient through (offset, colour)
    // stops, offsets running 0..1 from top to bottom.
    void gradient_shape(float x,float y,float w,float h,const auto& stops,float radius) const {
        using V=auroreengine::simple_renderer::vertex_data;
        const std::size_t n = std::size(stops);
        if(n < 2) return;
        const float left=(ox+x*scale)/renderer.frame_size.width,right=(ox+(x+w)*scale)/renderer.frame_size.width;
        const auto at=[&](float t){return (oy+(y+t*h)*scale)/renderer.frame_size.height;};
        auroreengine::simple_params parameters{};
        parameters.radius_px=std::max(radius*scale,0.001f);parameters.size_px={w*scale,h*scale};
        const std::size_t count = (n - 1) * 6;
        if(count <= 48) {
            std::array<V, 48> stack_verts{};
            std::size_t out = 0;
            for(std::size_t i=1;i<n;++i) {
                const auto& [t0,c0]=stops[i-1];const auto& [t1,c1]=stops[i];
                const V a{{left,at(t0)},c0,{0,t0}},b{{right,at(t0)},c0,{1,t0}},c{{left,at(t1)},c1,{0,t1}},d{{right,at(t1)},c1,{1,t1}};
                stack_verts[out++]=a; stack_verts[out++]=b; stack_verts[out++]=c;
                stack_verts[out++]=b; stack_verts[out++]=d; stack_verts[out++]=c;
            }
            renderer.draw_generic(std::span<const V>(stack_verts.data(), out), parameters);
            return;
        }
        std::vector<V> vertices;
        vertices.reserve(count);
        for(std::size_t i=1;i<n;++i) {
            const auto& [t0,c0]=stops[i-1];const auto& [t1,c1]=stops[i];
            const V a{{left,at(t0)},c0,{0,t0}},b{{right,at(t0)},c0,{1,t0}},c{{left,at(t1)},c1,{0,t1}},d{{right,at(t1)},c1,{1,t1}};
            vertices.insert(vertices.end(),{a,b,c,b,d,c});
        }
        renderer.draw_generic(vertices,parameters);
    }
    void gradient(float x,float y,float w,float h,glm::vec4 top,glm::vec4 bottom) const {
        // A vertical gradient keeps its profile, so only its width bleeds.
        if(x<=0.0f&&x+w>=1920.0f){x=left();w=right()-left();}
        using V=auroreengine::simple_renderer::vertex_data;
        const float left=(ox+x*scale)/renderer.frame_size.width,right=(ox+(x+w)*scale)/renderer.frame_size.width;
        const float upper=(oy+y*scale)/renderer.frame_size.height,lower=(oy+(y+h)*scale)/renderer.frame_size.height;
        const std::array<V,4> vertices{V{{left,upper},top,{0,0}},V{{right,upper},top,{1,0}},V{{left,lower},bottom,{0,1}},V{{right,lower},bottom,{1,1}}};
        renderer.draw_quad(vertices);
    }
    void hgradient(float x,float y,float w,float h,glm::vec4 left_color,glm::vec4 right_color) const {
        if(y<=0.0f&&y+h>=1080.0f){y=top();h=bottom()-top();}
        using V=auroreengine::simple_renderer::vertex_data;
        const float left=(ox+x*scale)/renderer.frame_size.width,right=(ox+(x+w)*scale)/renderer.frame_size.width;
        const float upper=(oy+y*scale)/renderer.frame_size.height,lower=(oy+(y+h)*scale)/renderer.frame_size.height;
        const std::array<V,4> vertices{V{{left,upper},left_color,{0,0}},V{{right,upper},right_color,{1,0}},V{{left,lower},left_color,{0,1}},V{{right,lower},right_color,{1,1}}};
        renderer.draw_quad(vertices);
    }
    void image(const auroreengine::texture& t,float x,float y,float w,float h,glm::vec4 color=glm::vec4(1)) const {
        renderer.draw_image(t,(ox+x*scale)/renderer.frame_size.width,(oy+y*scale)/renderer.frame_size.height,
            w*scale/renderer.frame_size.height,h*scale/renderer.frame_size.height,color);
    }
    void glass_image(const auroreengine::texture& t,float x,float y,float w,float h,glm::vec4 color) const {
        openxmb::xmb::draw_firmware_glass_icon(renderer,t,(ox+x*scale)/renderer.frame_size.width,(oy+y*scale)/renderer.frame_size.height,
            w*scale/renderer.frame_size.height,h*scale/renderer.frame_size.height,color);
    }
    static float pulse() {
        return 0.62f+0.94f*(0.5f+0.5f*std::sin(static_cast<float>(openxmb::xmb::animation_clock_seconds())*3.65f));
    }
    static double animation_seconds() {return openxmb::xmb::animation_clock_seconds();}
};
class media_icons {
    struct item { std::unique_ptr<auroreengine::texture> image,normal;std::future<void> ready,normal_ready; };
    std::map<std::string,item,std::less<>> images;
public:
    ~media_icons() { for(auto& [key,value]:images) {if(value.ready.valid()) value.ready.wait();if(value.normal_ready.valid())value.normal_ready.wait();} }
    void load(auroreengine::resource_loader& loader,std::string name) {
        if(images.contains(name)) return;
        auto& value=images[name];
        value.image=std::make_unique<auroreengine::texture>(loader.make_texture());
        value.ready=loader.loadTexture(value.image.get(),config::CONFIG.asset_directory/"icons"/(name+".png"));
        const auto normals=config::CONFIG.asset_directory/"normalmaps"/(name+".png");
        if(name.starts_with("theme/")&&std::filesystem::is_regular_file(normals)) {
            value.normal=std::make_unique<auroreengine::texture>(loader.make_texture(auroreengine::texture_encoding::linear));
            value.normal_ready=loader.loadTexture(value.normal.get(),normals);
        }
    }
    void box(const xmb_canvas& c,std::string_view name,float x,float y,float width,float height,float alpha=1) const {
        const auto it=images.find(name);if(it!=images.end()&&it->second.image->loaded) c.image(*it->second.image,x,y,width,height,{1,1,1,alpha});
    }
    float scaled_width(std::string_view name,float height) const {
        const auto it=images.find(name);
        if(it==images.end()||!it->second.image->loaded) return height;
        const auto& image=*it->second.image;
        return height*image.width/std::max(1,image.height);
    }
    void draw(const xmb_canvas& c,std::string_view name,float cx,float cy,float height,float alpha=0.85f,float focus=1) const {
        const auto it=images.find(name);if(it==images.end()||!it->second.image->loaded) return;
        const auto& t=*it->second.image;
        const float h=height*focus,w=h*t.width/std::max(1,t.height);
        if(config::CONFIG.iconGlassRefraction&&it->second.normal&&it->second.normal->loaded)
            c.glass_image(*it->second.normal,cx-w*0.5f,cy-h*0.5f,w,h,{utils::xmb_icon_colour(openxmb::xmb::wall_clock_now()),alpha});
        else c.image(t,cx-w*0.5f,cy-h*0.5f,w,h,{1,1,1,alpha});
    }
};
}
