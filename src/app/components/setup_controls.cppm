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
#include <utility>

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
// Text-local selection light from the 1080p PS3 captures (e.g. Internal Memory
// Card (PS2)): soft breathing bloom that hugs each word individually so spaces
// between words dip naturally rather than forming one hard rectangular bar.
// Disabled/greyed-out rows still show a softer grey focus glow so selection
// remains unmistakable.
inline void focus_glow(const xmb_canvas& c,float left,float baseline,float w,float size,float alpha=1,bool disabled=false) {
    const float cap=cap_height(size);
    const float pulse=xmb_canvas::pulse();
    const float glow_strength=disabled?srgb_linear(0.30F):srgb_linear(0.42F);
    const glm::vec3 rgb=disabled?glm::vec3{0.82F,0.84F,0.88F}:glm::vec3{1.0F,1.0F,1.0F};
    const float falloff=disabled?4.4F:4.8F;
    const float pad_y=cap*0.10F;
    c.glow(left+0.5F,baseline-cap-pad_y,std::max(w-1.0F,1.0F),cap+pad_y*1.6F,
           {rgb.r,rgb.g,rgb.b,glow_strength*pulse*alpha},cap*0.44F,falloff,0.82F);
}
// Per-word organic PS3 selection glow: splits multi-word text on spaces so each
// word receives its own snug pill bloom that hugs the word silhouette cleanly.
inline void focus_glow_text(const xmb_canvas& c,std::string_view shown,float x,float baseline,
                            float size,float alpha=1,bool centered=false,bool disabled=false) {
    if(shown.empty()) return;
    const float px=size*c.scale*static_cast<float>(config::CONFIG.textScale);
    const float total_w=c.renderer.text_width_pixels(shown,px)/c.scale;
    const float origin_x=centered?(x-total_w*0.5F):x;
    std::size_t pos=0;
    bool any=false;
    while(pos<shown.size()) {
        while(pos<shown.size()&&shown[pos]==' ') ++pos;
        if(pos>=shown.size()) break;
        const std::size_t start=pos;
        while(pos<shown.size()&&shown[pos]!=' ') ++pos;
        const float lead_w=start>0?c.renderer.text_width_pixels(shown.substr(0,start),px)/c.scale:0.0F;
        const float word_w=c.renderer.text_width_pixels(shown.substr(start,pos-start),px)/c.scale;
        focus_glow(c,origin_x+lead_w,baseline,word_w,size,alpha,disabled);
        any=true;
    }
    if(!any) focus_glow(c,origin_x,baseline,total_w,size,alpha,disabled);
}
inline void selectable_text(const xmb_canvas& c,std::string_view value,float x,float baseline,float size,
                            bool focused,float alpha=1,bool centered=false,bool localize=true,bool disabled=false) {
    const auto shown=localize?openxmb::localization::shell_locale::translate(value):std::string(value);
    if(focused) {
        focus_glow_text(c,shown,x,baseline,size,alpha,centered,disabled);
    }
    if(disabled) {
        const float da=alpha*(focused?0.58F:0.42F);
        c.text(std::string_view(shown),x,baseline,size,{0.82F,0.84F,0.88F,da},focused?0.48F*xmb_canvas::pulse():0,centered);
    } else {
        c.text(std::string_view(shown),x,baseline,size,{1,1,1,alpha},focused?1.08F*xmb_canvas::pulse():0,centered);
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
// Soft gradient-faded PS3 vertical scroll arrow (matched to system_plugin.rco
// tex_default_scroll_arrow_up/down and 1080p PS3 captures): bright white tip
// fading smoothly in sRGB to transparent at its base.
inline void scroll_arrow(const xmb_canvas& c,float x,float tip_y,bool up,float alpha=1) {
    constexpr float half_w=9.0F, height=11.5F;
    constexpr int slices=4;
    const float dir=up?1.0F:-1.0F;
    using V=auroreengine::simple_renderer::vertex_data;
    const auto point=[&](float px,float py) {return glm::vec2{(c.ox+px*c.scale)/c.renderer.frame_size.width,
                                                              (c.oy+py*c.scale)/c.renderer.frame_size.height};};
    const auto col=[&](float u) {
        const float s=0.95F*(1.0F-u)*(1.0F-u*0.25F);
        return glm::vec4{1.0F,1.0F,1.0F,srgb_linear(s)*alpha};
    };
    const auto vert=[&](float u,float side) {
        return V{point(x+side*half_w*u,tip_y+dir*height*u),col(u),{side*0.5F+0.5F,u}};
    };
    std::array<V,3+6*(slices-1)> vertices;
    std::size_t n=0;
    vertices[n++]=vert(0,0);
    vertices[n++]=vert(1.0F/slices,-1);
    vertices[n++]=vert(1.0F/slices,1);
    for(int i=1;i<slices;++i) {
        const float u0=static_cast<float>(i)/slices,u1=static_cast<float>(i+1)/slices;
        const V a=vert(u0,-1),b=vert(u0,1),d=vert(u1,-1),e=vert(u1,1);
        vertices[n++]=a;vertices[n++]=d;vertices[n++]=b;
        vertices[n++]=b;vertices[n++]=d;vertices[n++]=e;
    }
    c.renderer.draw_generic(std::span{vertices});
}
// Horizontal multi-stop strip helper for the PS3 concave Fresnel glass rod.
inline void horizontal_strip(const xmb_canvas& c,float cx,float top,float height,
                             std::span<const std::pair<float,glm::vec4>> stops) {
    if(stops.size()<2||height<=0.0F) return;
    using V=auroreengine::simple_renderer::vertex_data;
    const auto pt=[&](float px,float py) {return glm::vec2{(c.ox+px*c.scale)/c.renderer.frame_size.width,
                                                           (c.oy+py*c.scale)/c.renderer.frame_size.height};};
    std::array<V,64> verts{};
    std::size_t n=0;
    for(std::size_t i=1;i<stops.size()&&n+6<=verts.size();++i) {
        const float x0=cx+stops[i-1].first, x1=cx+stops[i].first;
        const glm::vec4 c0=stops[i-1].second, c1=stops[i].second;
        const V tl{pt(x0,top),c0,{0,0}}, tr{pt(x1,top),c1,{1,0}};
        const V bl{pt(x0,top+height),c0,{0,1}}, br{pt(x1,top+height),c1,{1,1}};
        verts[n++]=tl;verts[n++]=tr;verts[n++]=bl;
        verts[n++]=tr;verts[n++]=br;verts[n++]=bl;
    }
    c.renderer.draw_generic(std::span<const V>(verts.data(),n));
}
// Shared PS3 concave Fresnel glass scrollbar (measured 1:1 from 1080p PS3 XMB
// captures & system_plugin.rco): 12 px wide flush glass rod where BOTH the smoked
// translucent track and the frosted white-silver thumb have bright Fresnel rims on
// left & right edges and a smoothly darker concave core, plus soft gradient arrows.
inline void scrollbar_smooth(const xmb_canvas& c,float x,float top,float height,std::size_t count,
                             std::size_t visible,float first_pos,float alpha=1) {
    if(count==0||visible==0||height<=12.0F||alpha<=0.001F) return;
    const float fcount=static_cast<float>(count);
    const float fvis=static_cast<float>(visible);
    const float ratio=std::clamp(fvis/fcount,0.0F,1.0F);
    const float thumb=count<=visible?height:std::clamp(height*ratio,28.0F,height);
    const float max_first=count>visible?static_cast<float>(count-visible):0.0F;
    const float p=max_first>0.0F?std::clamp(first_pos/max_first,0.0F,1.0F):0.0F;
    const float ty=top+(height-thumb)*p;

    // 1. Subtle smoked-glass backing behind the track so it stays legible over bright themes
    const std::array<std::pair<float,glm::vec4>,5> backing{{
        {-6.2F,{0.0F,0.0F,0.0F,0.0F}},
        {-5.2F,{0.01F,0.01F,0.015F,0.34F*alpha}},
        { 0.0F,{0.01F,0.01F,0.015F,0.44F*alpha}},
        { 5.2F,{0.01F,0.01F,0.015F,0.34F*alpha}},
        { 6.2F,{0.0F,0.0F,0.0F,0.0F}},
    }};
    horizontal_strip(c,x,top,height,backing);

    // 2. Concave Fresnel smoked-glass track (bright rims at +-4.7 px, darker translucent center)
    const float tr_rim=srgb_linear(0.39F)*alpha;
    const float tr_mid=srgb_linear(0.28F)*alpha;
    const float tr_ctr=srgb_linear(0.20F)*alpha;
    const std::array<std::pair<float,glm::vec4>,9> track_stops{{
        {-6.2F,{1.0F,1.0F,1.0F,0.0F}},
        {-5.1F,{0.96F,0.96F,0.98F,tr_rim}},
        {-3.9F,{0.92F,0.92F,0.95F,tr_mid}},
        {-2.0F,{0.85F,0.85F,0.88F,tr_ctr*1.12F}},
        { 0.0F,{0.82F,0.82F,0.85F,tr_ctr}},
        { 2.0F,{0.85F,0.85F,0.88F,tr_ctr*1.12F}},
        { 3.9F,{0.92F,0.92F,0.95F,tr_mid}},
        { 5.1F,{0.96F,0.96F,0.98F,tr_rim}},
        { 6.2F,{1.0F,1.0F,1.0F,0.0F}},
    }};
    horizontal_strip(c,x,top,height,track_stops);

    // 3. Concave Fresnel frosted-white thumb (flush 12 px width, twin bright rims, darker pearl center)
    const float th_edge=srgb_linear(0.87F);
    const float th_mid =srgb_linear(0.75F);
    const float th_ctr =srgb_linear(0.56F);
    const std::array<std::pair<float,glm::vec4>,9> thumb_stops{{
        {-6.2F,{th_edge,th_edge,th_edge,0.0F}},
        {-5.1F,{th_edge,th_edge,th_edge,0.98F*alpha}},
        {-3.8F,{th_mid, th_mid, th_mid *1.01F,0.98F*alpha}},
        {-1.8F,{th_ctr*1.08F,th_ctr*1.08F,th_ctr*1.10F,0.97F*alpha}},
        { 0.0F,{th_ctr, th_ctr, th_ctr *1.02F,0.96F*alpha}},
        { 1.8F,{th_ctr*1.08F,th_ctr*1.08F,th_ctr*1.10F,0.97F*alpha}},
        { 3.8F,{th_mid, th_mid, th_mid *1.01F,0.98F*alpha}},
        { 5.1F,{th_edge,th_edge,th_edge,0.98F*alpha}},
        { 6.2F,{th_edge,th_edge,th_edge,0.0F}},
    }};
    horizontal_strip(c,x,ty,thumb,thumb_stops);
    // Subtle crisp top highlight & bottom separation under thumb
    c.rect(x-5.2F,ty,10.4F,1.0F,{1.0F,1.0F,1.0F,0.55F*alpha});
    if(ty+thumb<top+height-1.0F) {
        c.rect(x-5.2F,ty+thumb,10.4F,1.5F,{0.0F,0.0F,0.0F,0.32F*alpha});
    }

    // 4. PS3 soft gradient-faded overflow arrows (only when content extends above/below)
    if(first_pos>0.05F) scroll_arrow(c,x,top-23.0F,true,alpha);
    if(first_pos+fvis<fcount-0.05F) scroll_arrow(c,x,top+height+23.0F,false,alpha);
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
// Shared PS3 checkbox (matched 1:1 to system_plugin.rco tex_default_check & 1080p
// PS3 captures): hollow frosted rounded frame when unchecked; soft pearl-white
// recessed pillow square with a tapered sweeping royal-blue checkmark extending
// cleanly past the top-right corner when checked; uniformly dimmed when disabled.
inline void checkbox(const xmb_canvas& c,float x,float y,std::string_view label,bool checked,
                     bool focused,float alpha=1,bool disabled=false,bool localize=true,float text_size=22.0F) {
    constexpr float box=22.0F;
    const float vis=alpha*(disabled?0.42F:1.0F);
    if(focused) {
        const glm::vec4 gc=disabled
            ? glm::vec4{0.78F,0.80F,0.84F,srgb_linear(0.28F)*xmb_canvas::pulse()*alpha}
            : glm::vec4{1.0F,1.0F,1.0F,srgb_linear(0.38F)*xmb_canvas::pulse()*alpha};
        c.glow(x,y,box,box,gc,3.5F,4.5F,0.2F);
    }
    // Soft drop shadow behind box
    c.glow(x+0.5F,y+1.0F,box,box,{0.0F,0.0F,0.0F,0.42F*vis},3.5F,2.2F,0.4F);

    if(!checked) {
        // Unchecked PS3 box: hollow translucent frosted-white rounded border (frame 0 of tex_default_check)
        c.shape(x,y,box,box,{0.88F,0.90F,0.94F,0.88F*vis},3.8F,2.1F,0.05F);
    } else {
        // Checked PS3 box: soft frosted pearl-white pillow square with brighter beveled rim
        c.shape(x,y,box,box,{0.92F,0.94F,0.97F,0.96F*vis},3.8F,0.0F,1.0F);
        const std::array<std::pair<float,glm::vec4>,3> pillow{{
            {0.00F,{srgb_linear(0.89F),srgb_linear(0.90F),srgb_linear(0.92F),0.96F*vis}},
            {0.55F,{srgb_linear(0.75F),srgb_linear(0.77F),srgb_linear(0.81F),0.96F*vis}},
            {1.00F,{srgb_linear(0.84F),srgb_linear(0.86F),srgb_linear(0.89F),0.96F*vis}},
        }};
        c.gradient_shape(x+1.5F,y+1.5F,box-3.0F,box-3.0F,pillow,2.6F);
        // Subtle inner top-edge highlight + bottom-edge rim depth
        c.shape(x,y,box,box,{1.0F,1.0F,1.0F,0.62F*vis},3.8F,1.4F,0.0F);

        // Tapered sweeping PS3 royal-blue checkmark (matched to frame 6 of tex_default_check):
        // narrow upper-left entry -> bold triangular knee -> sweeping tail past top-right corner
        using V=auroreengine::simple_renderer::vertex_data;
        const auto pt=[&](glm::vec2 p) {return glm::vec2{(c.ox+p.x*c.scale)/c.renderer.frame_size.width,
                                                         (c.oy+p.y*c.scale)/c.renderer.frame_size.height};};
        const auto draw_check=[&](glm::vec2 off,glm::vec4 col_hi,glm::vec4 col_lo) {
            const glm::vec2 p_tl  = glm::vec2{x+ 1.6F, y+ 2.0F}+off; // upper-left pointed start
            const glm::vec2 p_l_in= glm::vec2{x+ 4.4F, y+ 4.2F}+off; // inner-left shoulder
            const glm::vec2 p_l_ot= glm::vec2{x+ 4.2F, y+ 9.4F}+off; // outer-left mid
            const glm::vec2 p_k_in= glm::vec2{x+10.2F, y+11.2F}+off; // inner V notch
            const glm::vec2 p_k_bt= glm::vec2{x+ 9.2F, y+19.8F}+off; // bottom apex
            const glm::vec2 p_k_rt= glm::vec2{x+11.8F, y+18.4F}+off; // lower-right bend
            const glm::vec2 p_m_up= glm::vec2{x+19.0F, y+ 4.4F}+off; // mid-tail upper
            const glm::vec2 p_m_lo= glm::vec2{x+19.8F, y+ 8.4F}+off; // mid-tail lower
            const glm::vec2 p_tip = glm::vec2{x+28.8F, y- 3.4F}+off; // sharp sweeping outer tip

            const std::array<V,21> verts{{
                // Upper-left entry wedge
                {pt(p_tl),col_hi,{0,0}},   {pt(p_l_in),col_hi,{1,0}}, {pt(p_l_ot),col_lo,{0,1}},
                // Left stroke body into knee
                {pt(p_l_in),col_hi,{0,0}}, {pt(p_k_in),col_hi,{1,0}}, {pt(p_l_ot),col_lo,{0,1}},
                {pt(p_k_in),col_hi,{0,0}}, {pt(p_k_bt),col_lo,{1,0}}, {pt(p_l_ot),col_lo,{0,1}},
                // Bold bottom knee fill
                {pt(p_k_in),col_hi,{0,0}}, {pt(p_k_rt),col_lo,{1,0}}, {pt(p_k_bt),col_lo,{0,1}},
                // Sweeping upward tail body
                {pt(p_k_in),col_hi,{0,0}}, {pt(p_m_up),col_hi,{1,0}}, {pt(p_k_rt),col_lo,{0,1}},
                {pt(p_m_up),col_hi,{0,0}}, {pt(p_m_lo),col_lo,{1,0}}, {pt(p_k_rt),col_lo,{0,1}},
                // Needle-tapered tail tip extending past top-right corner
                {pt(p_m_up),col_hi,{0,0}}, {pt(p_tip), col_hi,{1,0}}, {pt(p_m_lo),col_lo,{0,1}},
            }};
            c.renderer.draw_generic(std::span{verts});
        };
        // Subtle blue-black cast shadow onto the silver pillow box
        const glm::vec4 sh{0.01F,0.03F,0.10F,0.34F*vis};
        draw_check({0.8F,1.5F},sh,sh);
        // Volumetric two-tone PS3 azure/cobalt blue checkmark
        const glm::vec4 blue_hi{srgb_linear(0.24F),srgb_linear(0.62F),srgb_linear(1.00F),0.98F*vis};
        const glm::vec4 blue_lo{srgb_linear(0.08F),srgb_linear(0.36F),srgb_linear(0.84F),0.98F*vis};
        draw_check({0.0F,0.0F},blue_hi,blue_lo);
    }
    if(!label.empty()) {
        selectable_text(c,label,x+36,y+18,text_size,focused,alpha,false,localize,disabled);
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
