#pragma once
// Shared by the module and the GPU tests. The includer imports auroreengine
// and includes video_color.hpp and the standard headers.
namespace render {
// Maps a decoded frame onto the engine's video_surface description.
inline auroreengine::video_picture video_picture_of(const openxmb::video::frame& frame) {
  using openxmb::video::pixel_format;
  auroreengine::video_picture out;
  out.width=frame.width;out.height=frame.height;
  const auto p=video_detail::parameters(frame);
  out.matrix={p.kr,p.kb,p.y_offset,p.y_scale,p.chroma_scale};
  if(frame.format==pixel_format::rgba) {
    out.layout=auroreengine::video_layout::rgba;
    out.planes[0]={frame.rgba,static_cast<std::size_t>(frame.width)*4,frame.width,frame.height};
    return out;
  }
  out.layout=frame.format==pixel_format::nv12?auroreengine::video_layout::nv12:auroreengine::video_layout::yuv420p;
  for(int i=0;i<(frame.format==pixel_format::nv12?2:3);++i) {
    const auto& plane=frame.planes[i];
    out.planes[i]={plane.bytes,static_cast<std::size_t>(plane.stride),plane.width,plane.height};
  }
  return out;
}

class video_texture {
public:
  struct statistics {
    std::uint64_t gpu_frames{},rgba_frames{},cpu_fallback_frames{},uploaded_bytes{};
    double upload_record_ms{};
  };
  // native_supported=false converts YUV on the CPU and uploads RGBA.
  video_texture(auroreengine::rhi::Device& device,bool native_supported,std::function<void()> wait)
    :surface_(device,std::move(wait)),native_supported_(native_supported) {}
  bool upload(auroreengine::rhi::CommandList& command,int index,unsigned count,const openxmb::video::frame& picture) {
    if(index<0||static_cast<unsigned>(index)>=count||count==0) return false;
    const auto began=std::chrono::steady_clock::now();
    static_cast<void>(video_detail::layout(picture)); // validates planes and strides
    const bool native=picture.format!=openxmb::video::pixel_format::rgba;
    const bool gpu=native&&native_supported_;
    std::vector<std::uint8_t> fallback;
    auroreengine::video_picture description;
    if(gpu||!native) description=video_picture_of(picture);
    else {
      fallback=video_detail::rgba_fallback(picture);++stats_.cpu_fallback_frames;
      description.width=picture.width;description.height=picture.height;
      description.planes[0]={fallback,static_cast<std::size_t>(picture.width)*4,picture.width,picture.height};
    }
    stats_.uploaded_bytes+=surface_.upload(command,static_cast<unsigned>(index),count,description);
    if(gpu) ++stats_.gpu_frames; else ++stats_.rgba_frames;
    stats_.upload_record_ms+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-began).count();
    return true;
  }
  void reset() {surface_.reset();}
  auroreengine::rhi::TextureRef texture() const {return surface_.texture();}
  const auroreengine::rhi::RenderTarget& target() const {return surface_.target();}
  int width() const {return surface_.width();}
  int height() const {return surface_.height();}
  bool ready() const {return surface_.ready();}
  bool gpu_conversion() const {return surface_.ready()&&surface_.layout()!=auroreengine::video_layout::rgba;}
  const statistics& stats() const {return stats_;}
  bool native_enabled() const {return native_supported_;}
private:
  auroreengine::video_surface surface_;
  bool native_supported_;
  statistics stats_{};
};
}
