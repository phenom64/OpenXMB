module;
#include "../../localization/shell_locale.hpp"
#include "openxmb/setup/value_motion.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <span>
#include <string>
#include <string_view>

export module openxmb.app:setup_controls;
import :xmb_presentation;
import :dialog_chrome;
import auroreengine;
import glm;
import openxmb.config;

export namespace app::setup_controls {

inline float srgb_linear(float value) {
    const float v=std::clamp(value,0.0F,1.0F);
    return v<=0.04045F?v/12.92F:std::pow((v+0.055F)/1.055F,2.4F);
}
inline float width(const xmb_canvas& c,std::string_view value,float size,bool localize=true) {
    const auto shown=localize?openxmb::localization::shell_locale::translate(value):std::string(value);
    return c.renderer.text_width_pixels(shown,size*c.scale*config::CONFIG.textScale)/c.scale;
}
inline void text(const xmb_canvas& c,std::string_view value,float x,float baseline,float size,
                 bool focused=false,float alpha=1,bool centered=false,bool localize=true) {
    const auto shown=localize?openxmb::localization::shell_locale::translate(value):std::string(value);
    c.text(std::string_view(shown),x,baseline,size,{1,1,1,alpha},focused?0.54F*xmb_canvas::pulse():0,centered);
}
// Approximate cap height of the shell's sans-serif at a design size.
inline float cap_height(float size) {
    return 0.72F*size*static_cast<float>(config::CONFIG.textScale);
}
// Text-local selection light from the 1080p setup stills (list row, date
// segment, Yes/No): a soft white wash over the focused text's cap band that
// reads ~0.4 sRGB between the glyphs together with the glyph halo and decays
// by e every ~2.6 px outside it. It breathes with the glyph halo.
// Disabled/greyed-out rows still show a softer grey focus glow (025235) so
// keyboard/controller selection remains unmistakable.
inline void focus_glow(const xmb_canvas& c,float left,float baseline,float w,float size,float alpha=1,bool disabled=false) {
    const float cap=cap_height(size);
    const float glow_strength=disabled?srgb_linear(0.24F):srgb_linear(0.36F);
    const glm::vec3 rgb=disabled?glm::vec3{0.72F,0.74F,0.78F}:glm::vec3{1.0F,1.0F,1.0F};
    c.glow(left+1,baseline-cap,std::max(w-2,0.0F),cap,
           {rgb.r,rgb.g,rgb.b,glow_strength*xmb_canvas::pulse()*alpha},3.0F,2.6F,1.0F);
}
inline void selectable_text(const xmb_canvas& c,std::string_view value,float x,float baseline,float size,
                            bool focused,float alpha=1,bool centered=false,bool localize=true,bool disabled=false) {
    if(focused) {
        const float w=width(c,value,size,localize);
        focus_glow(c,centered?x-w*0.5F:x,baseline,w,size,alpha,disabled);
    }
    const auto shown=localize?openxmb::localization::shell_locale::translate(value):std::string(value);
    if(disabled) {
        const float da=alpha*(focused?0.52F:0.38F);
        c.text(std::string_view(shown),x,baseline,size,{0.78F,0.80F,0.84F,da},focused?0.32F*xmb_canvas::pulse():0,centered);
    } else {
        c.text(std::string_view(shown),x,baseline,size,{1,1,1,alpha},focused?0.54F*xmb_canvas::pulse():0,centered);
    }
}
inline void changing_text(const xmb_canvas& c,std::string_view previous,std::string_view current,
                          float x,float baseline,float size,const openxmb::setup::ValueMotion& motion,
                          bool focused,float alpha=1) {
    if(previous==current) {text(c,current,x,baseline,size,focused,alpha,true,false);return;}
    if(motion.outgoing_alpha>0)
        text(c,previous,x,baseline+motion.outgoing_offset,size,focused,alpha*motion.outgoing_alpha,true,false);
    if(motion.incoming_alpha>0)
        text(c,current,x,baseline+motion.incoming_offset,size,focused,alpha*motion.incoming_alpha,true,false);
}
inline void triangle(const xmb_canvas& c,glm::vec2 a,glm::vec2 b,glm::vec2 d,glm::vec4 colour) {
    using V=auroreengine::simple_renderer::vertex_data;
    const auto point=[&](glm::vec2 p) {return glm::vec2{(c.ox+p.x*c.scale)/c.renderer.frame_size.width,
                                                      (c.oy+p.y*c.scale)/c.renderer.frame_size.height};};
    c.renderer.draw_generic(std::array{V{point(a),colour,{0,0}},V{point(b),colour,{1,0}},V{point(d),colour,{0,1}}});
}
inline void vertical_arrow(const xmb_canvas& c,float x,float y,bool up,float alpha=1) {
    triangle(c,{x,y+(up?-6.0F:6.0F)},{x-6,y+(up?5.0F:-5.0F)},
             {x+6,y+(up?5.0F:-5.0F)},{1,1,1,alpha});
}
// Date-segment spinner mark: ~13 px wide and 7 px tall in the reference,
// pointing away from the digits from a base at base_y, with a faint rim
// standing in for the recording's soft edge.
inline void spin_arrow(const xmb_canvas& c,float x,float base_y,bool up,float alpha=1) {
    const float s=up?-1.0F:1.0F;
    triangle(c,{x,base_y+s*8.0F},{x-7.7F,base_y-s*0.6F},{x+7.7F,base_y-s*0.6F},{1,1,1,srgb_linear(0.40F)*alpha});
    triangle(c,{x,base_y+s*7.0F},{x-6.5F,base_y},{x+6.5F,base_y},{1,1,1,alpha});
}
// Page arrows after a 25 fps trace of the reference recording. Both arrows
// repeat a 2.52 s outward sweep in mirror image: the tip appears 252 px from
// its screen edge and drifts 76 px outwards over 1.76 s, brightening with an
// ease-out over 0.84 s, holding until 1.36 s and fading out linearly by
// 2.28 s; it then stays hidden until the cycle restarts. The shape is ~28 px
// long and ~26 px tall at its base, peaking at ~0.65 sRGB at the tip and
// fading evenly (in sRGB) to nothing at the base.
inline void page_arrow(const xmb_canvas& c,bool left,float alpha=1) {
    constexpr int period_ms=2520;
    constexpr float travel=1.76F,rise=0.84F,hold=1.36F,gone=2.28F;
    constexpr float start=252,drift=76,length=28,half_height=13,peak=0.65F;
    constexpr int slices=4;
    const auto ms=static_cast<long long>(xmb_canvas::animation_seconds()*1000.0)%period_ms;
    const float t=static_cast<float>(ms)/1000.0F;
    const float level=t<rise?1-(1-t/rise)*(1-t/rise):t<hold?1.0F:t<gone?(gone-t)/(gone-hold):0.0F;
    if(level<=0||alpha<=0) return;
    const float edge=start-drift*std::min(t/travel,1.0F);
    const float tip=left?edge:1920.0F-edge,toward=left?1.0F:-1.0F;
    using V=auroreengine::simple_renderer::vertex_data;
    const auto point=[&](float x,float y) {return glm::vec2{(c.ox+x*c.scale)/c.renderer.frame_size.width,
                                                        (c.oy+y*c.scale)/c.renderer.frame_size.height};};
    const auto colour=[&](float u) {return glm::vec4{1,1,1,srgb_linear(peak*level*(1-u))*alpha};};
    const auto vertex=[&](float u,float side) {
        return V{point(tip+toward*length*u,540+side*half_height*u),colour(u),{u,side*0.5F+0.5F}};
    };
    std::array<V,3+6*(slices-1)> vertices;
    std::size_t n=0;
    vertices[n++]=vertex(0,0);vertices[n++]=vertex(1.0F/slices,-1);vertices[n++]=vertex(1.0F/slices,1);
    for(int i=1;i<slices;++i) {
        const float u0=static_cast<float>(i)/slices,u1=static_cast<float>(i+1)/slices;
        const V a=vertex(u0,-1),b=vertex(u0,1),d=vertex(u1,-1),e=vertex(u1,1);
        vertices[n++]=a;vertices[n++]=d;vertices[n++]=b;
        vertices[n++]=b;vertices[n++]=d;vertices[n++]=e;
    }
    c.renderer.draw_generic(std::span{vertices});
}
// Shared PS3 glass-tube vertical scrollbar (matched to 025235, 025711 and Initial Setup):
// recessed dark translucent trough with crisp outer bevel, 3D horizontally shaded metallic
// thumb with specular center ridge, and clean geometric overflow chevrons.
inline void scrollbar_smooth(const xmb_canvas& c,float x,float top,float height,std::size_t count,
                             std::size_t visible,float first_pos,float alpha=1) {
    if(count==0||visible==0||height<=12.0F||alpha<=0.001F) return;
    // Recessed glass trough (10 px wide centered on x)
    c.rect(x-5.0F,top,10.0F,height,{0.03F,0.03F,0.04F,0.68F*alpha});
    c.rect(x-5.0F,top,1.0F,height,{1.0F,1.0F,1.0F,0.20F*alpha});
    c.rect(x+4.0F,top,1.0F,height,{1.0F,1.0F,1.0F,0.16F*alpha});
    c.rect(x-4.0F,top,8.0F,1.0F,{1.0F,1.0F,1.0F,0.18F*alpha});
    c.rect(x-4.0F,top+height-1.0F,8.0F,1.0F,{1.0F,1.0F,1.0F,0.14F*alpha});
    c.rect(x-1.0F,top+1.0F,2.0F,height-2.0F,{1.0F,1.0F,1.0F,0.06F*alpha});

    const float fcount=static_cast<float>(count);
    const float fvis=static_cast<float>(visible);
    const float ratio=std::clamp(fvis/fcount,0.0F,1.0F);
    const float thumb=count<=visible?height:std::clamp(height*ratio,24.0F,height);
    const float max_first=count>visible?static_cast<float>(count-visible):0.0F;
    const float p=max_first>0.0F?std::clamp(first_pos/max_first,0.0F,1.0F):0.0F;
    const float ty=top+(height-thumb)*p;

    // 3D cylindrical shaded metallic silver-white thumb
    c.rect(x-4.5F,ty,9.0F,thumb,{0.64F,0.66F,0.70F,0.92F*alpha});
    c.rect(x-3.5F,ty,7.0F,thumb,{0.86F,0.88F,0.91F,0.96F*alpha});
    c.rect(x-1.5F,ty,3.0F,thumb,{1.00F,1.00F,1.00F,0.98F*alpha});
    c.rect(x-4.5F,ty,9.0F,1.5F,{1.00F,1.00F,1.00F,0.85F*alpha});
    c.rect(x-4.5F,ty+thumb-1.5F,9.0F,1.5F,{0.35F,0.36F,0.40F,0.85F*alpha});

    if(first_pos>0.05F) vertical_arrow(c,x,top-14.0F,true,0.88F*alpha);
    if(first_pos+fvis<fcount-0.05F) vertical_arrow(c,x,top+height+14.0F,false,0.88F*alpha);
}
inline void scrollbar(const xmb_canvas& c,float x,float top,float height,std::size_t count,
                      std::size_t visible,std::size_t first,float alpha=1) {
    scrollbar_smooth(c,x,top,height,count,visible,static_cast<float>(first),alpha);
}
inline void stroke(const xmb_canvas& c,glm::vec2 a,glm::vec2 b,float thickness,float alpha,
                   glm::vec3 rgb={1.0F,1.0F,1.0F}) {
    const auto delta=b-a;
    const float length=std::hypot(delta.x,delta.y);
    if(length<=0) return;
    const glm::vec2 normal{-delta.y*thickness/(2*length),delta.x*thickness/(2*length)};
    const glm::vec4 col{rgb.r,rgb.g,rgb.b,alpha};
    triangle(c,a+normal,a-normal,b+normal,col);
    triangle(c,b+normal,a-normal,b-normal,col);
}
// Shared PS3 checkbox (matched to 025235 & Initial Setup): crisp beveled silver-white box,
// royal-blue checkmark extending cleanly above top-right corner, and greyed-out focus glow
// when disabled/locked so selection is always unmistakable.
inline void checkbox(const xmb_canvas& c,float x,float y,std::string_view label,bool checked,
                     bool focused,float alpha=1,bool disabled=false,bool localize=true,float text_size=22.0F) {
    if(focused) {
        const glm::vec4 gc=disabled
            ? glm::vec4{0.72F,0.74F,0.78F,0.26F*xmb_canvas::pulse()*alpha}
            : glm::vec4{1.0F,1.0F,1.0F,0.36F*xmb_canvas::pulse()*alpha};
        c.glow(x,y,21,21,gc,2,4,0);
    }
    const float ba=alpha*(disabled?0.46F:0.94F);
    c.rect(x,y,21,21,{0.84F,0.86F,0.90F,ba},2);
    c.gradient(x+1.5F,y+1.5F,18,18,
               disabled?glm::vec4{0.34F,0.36F,0.40F,ba}:glm::vec4{0.74F,0.78F,0.84F,ba},
               disabled?glm::vec4{0.46F,0.48F,0.52F,ba}:glm::vec4{0.94F,0.96F,0.99F,ba});
    if(checked) {
        const glm::vec3 blue=disabled?glm::vec3{0.26F,0.44F,0.68F}:glm::vec3{0.10F,0.46F,0.96F};
        const float ca=alpha*(disabled?0.72F:0.98F);
        stroke(c,{x+4.0F,y+10.5F},{x+9.0F,y+16.0F},3.0F,ca,blue);
        stroke(c,{x+8.5F,y+16.0F},{x+22.5F,y-1.5F},3.2F,ca,blue);
    }
    if(!label.empty()) {
        selectable_text(c,label,x+34,y+18,text_size,focused,alpha,false,localize,disabled);
    }
}
// Setup name field after the 1080p reference still: a crisp ~1.5 px rim at
// ~0.21 sRGB around a flat ~0.05 sRGB interior, corners rounded ~4 px and no
// inner glow. Text placement matches the shared message field. The setup
// stage is black, so sRGB levels convert directly to linear alpha.
inline void field(const xmb_canvas& c,float x,float y,float w,float h,std::string_view value,float alpha=1) {
    const float rim=srgb_linear(0.21F),fill=srgb_linear(0.05F);
    c.shape(x,y,w,h,{1,1,1,rim*alpha},4.0F,0.8F,fill/rim);
    auto& r=c.renderer;
    const float pixels=dialog_chrome::field_text_size*c.scale*static_cast<float>(config::CONFIG.textScale);
    const auto metrics=r.text_line_metrics_pixels(pixels)/c.scale;
    const float baseline=y+h*0.5F+(metrics.x-metrics.y)*0.5F;
    r.set_clip((c.ox+(x+2)*c.scale)/r.frame_size.width,(c.oy+y*c.scale)/r.frame_size.height,
               (w-4)*c.scale/r.frame_size.width,h*c.scale/r.frame_size.height);
    c.text(value,x+7,baseline,dialog_chrome::field_text_size,{1,1,1,alpha});
    r.reset_clip();
}
}
