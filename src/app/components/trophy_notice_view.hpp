#pragma once
#include "dialog_text_layout.hpp"
#include "openxmb/xmb/trophy_notice.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <string_view>
#include <type_traits>
#include <vector>

namespace app::trophy_notice_view {
// Resolved content of the front notice. Strings are already translated. The
// art column is reserved whenever art_slot is set; art is drawn only once the
// caller has a texture whose upload has completed (null otherwise).
// When `label` is empty, `title` is vertically centred as a single-line PS3
// notification ("Alex is now online.", "Screenshot saved", etc.).
template<class Texture,class Colour> struct Notice {
    std::string_view label,grade;
    Colour grade_colour;
    std::string_view title;
    bool art_slot{};
    const Texture* art{};
};

// Unified PS3 top-right notification toast renderer for both the in-shell XMB
// and the passive in-game overlay host (friends, trophies, screenshots, system
// updates). Renders the authentic PS3 translucent frosted-glass rounded card
// with deep soft drop shadow, crisp translucent rim, shadowed left icon, and
// single-line or two-line text.
// Coordinates are framebuffer pixels of the renderer's current target extent;
// scale maps 1080p typography. Renderer is the engine's gui_renderer.
template<class Renderer,class Texture,class Colour>
void draw(Renderer& renderer,const Notice<Texture,Colour>& notice,float alpha,float x,float y,float w,float h,float scale) {
    if(alpha<=0.0F)return;
    const auto frame_w=static_cast<float>(renderer.frame_size.width),frame_h=static_cast<float>(renderer.frame_size.height);
    if(frame_w<=0.0F||frame_h<=0.0F)return;

    using Simple=std::remove_pointer_t<decltype(renderer.get_simple_renderer())>;
    using Params=typename Simple::params;
    using Vertex=typename Simple::vertex_data;

    // Inset the glass pill inside (x, y, w, h) so the deep drop shadow renders
    // cleanly without clipping inside the passive overlay window's framebuffer.
    const float inset_x=std::min(10.0F*scale,w*0.04F);
    const float inset_top=std::min(5.0F*scale,h*0.08F);
    const float inset_bot=std::min(11.0F*scale,h*0.14F);
    const float cx=x+inset_x,cy=y+inset_top;
    const float cw=std::max(1.0F,w-2.0F*inset_x),ch=std::max(1.0F,h-inset_top-inset_bot);
    const float radius=std::max(1.0F,5.5F*scale);

    // 1. Deep multi-layered soft outer drop shadow (matches PS3 popup depth).
    auto draw_shadow=[&](float ox,float oy,float falloff,float shadow_a) {
        const float spread=falloff*3.6F;
        Params params{};
        params.radius_px=radius;
        params.edge_falloff_px=-falloff;
        params.edge_fill=1.0F;
        params.size_px={cw+2.0F*spread,ch+2.0F*spread};
        params.inset_px=spread;
        renderer.draw_rect({(cx+ox-spread)/frame_w,(cy+oy-spread)/frame_h},
            {(cw+2.0F*spread)/frame_w,(ch+2.0F*spread)/frame_h},
            Colour{0.0F,0.0F,0.0F,shadow_a*alpha},params);
    };
    draw_shadow(3.0F*scale,5.5F*scale,std::max(1.0F,6.8F*scale),0.54F);
    draw_shadow(1.5F*scale,2.5F*scale,std::max(1.0F,3.2F*scale),0.58F);

    // 2. Translucent PS3 frosted charcoal-slate vertical gradient pill.
    //    Linear-light stops calibrated for sRGB output (~38% -> ~28% -> ~20% grey).
    {
        const float left=cx/frame_w,right=(cx+cw)/frame_w;
        const auto at=[&](float t){return (cy+t*ch)/frame_h;};
        const std::array<std::pair<float,Colour>,3> stops{{
            {0.0F, Colour{0.118F,0.118F,0.128F,0.78F*alpha}},
            {0.5F, Colour{0.064F,0.064F,0.072F,0.82F*alpha}},
            {1.0F, Colour{0.032F,0.032F,0.038F,0.86F*alpha}},
        }};
        std::vector<Vertex> vertices;
        vertices.reserve(12);
        for(std::size_t i=1;i<stops.size();++i) {
            const auto& [t0,c0]=stops[i-1];const auto& [t1,c1]=stops[i];
            const Vertex a{{left,at(t0)},c0,{0.0F,t0}},b{{right,at(t0)},c0,{1.0F,t0}},
                         c{{left,at(t1)},c1,{0.0F,t1}},d{{right,at(t1)},c1,{1.0F,t1}};
            vertices.insert(vertices.end(),{a,b,c,b,d,c});
        }
        Params params{};
        params.radius_px=radius;
        params.size_px={cw,ch};
        renderer.draw_generic(vertices,params);
    }

    // 3. Outer dark hairline + crisp translucent bright inner bevel rim.
    {
        const float rim_pad=std::max(1.0F,1.0F*scale);
        Params outer{};
        outer.radius_px=radius+rim_pad;
        outer.edge_falloff_px=std::max(1.0F,1.2F*scale);
        outer.edge_fill=0.0F;
        outer.size_px={cw+2.0F*rim_pad,ch+2.0F*rim_pad};
        renderer.draw_rect({(cx-rim_pad)/frame_w,(cy-rim_pad)/frame_h},
            {(cw+2.0F*rim_pad)/frame_w,(ch+2.0F*rim_pad)/frame_h},
            Colour{0.0F,0.0F,0.0F,0.42F*alpha},outer);

        Params inner{};
        inner.radius_px=radius;
        inner.edge_falloff_px=std::max(1.0F,1.35F*scale);
        inner.edge_fill=0.0F;
        inner.size_px={cw,ch};
        renderer.draw_rect({cx/frame_w,cy/frame_h},{cw/frame_w,ch/frame_h},
            Colour{1.0F,1.0F,1.0F,0.28F*alpha},inner);
    }

    // 4. Left icon with subtle PS3 raised drop shadow.
    const float pad_x=16.0F*scale;
    const float icon=std::max(1.0F,ch*0.66F);
    const float ix=cx+pad_x,iy=cy+(ch-icon)*0.5F;
    if(notice.art) {
        const int isz=static_cast<int>(std::lround(icon));
        renderer.draw_image_sized(*notice.art,(ix+2.0F*scale)/frame_w,(iy+3.0F*scale)/frame_h,isz,isz,Colour{0.0F,0.0F,0.0F,0.45F*alpha});
        renderer.draw_image_sized(*notice.art,ix/frame_w,iy/frame_h,isz,isz,Colour{1.0F,1.0F,1.0F,alpha});
    }

    // 5. Crisp white typography with PS3 text shadow (single-line or two-line).
    const float text_x=notice.art_slot?(ix+icon+16.0F*scale):(cx+pad_x);
    const float max_text_w=std::max(0.0F,cx+cw-pad_x-text_x);
    if(notice.label.empty()) {
        const float title_size=24.0F*scale;
        const float title_y=cy+ch*0.5F+title_size*0.33F;
        const auto title=dialog_text::ellipsize(notice.title,max_text_w,[&](auto value){return renderer.text_width_pixels(value,title_size);});
        renderer.draw_text_pixels(title,text_x,title_y,title_size,Colour{1.0F,1.0F,1.0F,alpha},0.85F);
    } else {
        const float line_size=21.0F*scale,title_size=23.0F*scale;
        const float label_y=cy+ch*0.40F,title_y=cy+ch*0.79F;
        renderer.draw_text_pixels(notice.label,text_x,label_y,line_size,Colour{1.0F,1.0F,1.0F,alpha},0.85F);
        if(!notice.grade.empty())
            renderer.draw_text_pixels(notice.grade,text_x+renderer.text_width_pixels(notice.label,line_size)+12.0F*scale,label_y,line_size,notice.grade_colour,0.85F);
        const auto title=dialog_text::ellipsize(notice.title,max_text_w,[&](auto value){return renderer.text_width_pixels(value,title_size);});
        renderer.draw_text_pixels(title,text_x,title_y,title_size,Colour{1.0F,1.0F,1.0F,alpha},0.85F);
    }
}

// Compute a snug PS3 toast width right-aligned inside [min_w, max_w] so short
// notices ("Marcus is now online.", "Screenshot saved") match the compact PS3
// proportions while longer notices expand gracefully.
template<class Renderer,class Texture,class Colour>
float preferred_width(Renderer& renderer,const Notice<Texture,Colour>& notice,float h,float scale,float min_w,float max_w) {
    const float inset_x=std::min(10.0F*scale,max_w*0.04F);
    const float inset_top=std::min(5.0F*scale,h*0.08F);
    const float inset_bot=std::min(11.0F*scale,h*0.14F);
    const float ch=std::max(1.0F,h-inset_top-inset_bot);
    const float pad_x=16.0F*scale;
    const float icon=std::max(1.0F,ch*0.66F);
    float text_w=0.0F;
    if(notice.label.empty()) {
        text_w=renderer.text_width_pixels(notice.title,24.0F*scale);
    } else {
        float top_w=renderer.text_width_pixels(notice.label,21.0F*scale);
        if(!notice.grade.empty())
            top_w+=12.0F*scale+renderer.text_width_pixels(notice.grade,21.0F*scale);
        text_w=std::max(top_w,renderer.text_width_pixels(notice.title,23.0F*scale));
    }
    const float content_w=(notice.art_slot?(pad_x+icon+16.0F*scale):pad_x)+text_w+24.0F*scale;
    return std::clamp(content_w+2.0F*inset_x,min_w,max_w);
}
} // namespace app::trophy_notice_view
