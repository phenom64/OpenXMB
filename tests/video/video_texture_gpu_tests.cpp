#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>
#include "../../src/render/video_color.hpp"

import auroreengine;
import vulkan_hpp;

#include "../../src/render/video_texture_impl.hpp"

// Real-GPU check of the engine video_surface behind render::video_texture:
// fragment YUV conversion against the CPU reference, RGBA and CPU fallback
// uploads, staging-slot reuse across frames in flight, and reconfiguration,
// all under Vulkan validation.
namespace rhi=auroreengine::rhi;
namespace video=openxmb::video;
void check(bool value,const char* message){if(!value)throw std::runtime_error(message);}
video::frame fixture(int width,int height,bool nv12,video::color_matrix matrix,bool full) {
  video::frame frame;frame.width=width;frame.height=height;frame.matrix=matrix;frame.full_range=full;
  frame.format=nv12?video::pixel_format::nv12:video::pixel_format::yuv420p;
  for(int i=0;i<(nv12?2:3);++i) {
    auto& plane=frame.planes[i];plane.width=i?(width+1)/2:width;plane.height=i?(height+1)/2:height;
    plane.stride=plane.width*(nv12&&i==1?2:1)+3;
    plane.bytes.resize(static_cast<std::size_t>(plane.stride)*plane.height,0xee);
    for(int y=0;y<plane.height;++y)for(int x=0;x<plane.width;++x) {
      const auto offset=static_cast<std::size_t>(y)*plane.stride+x*(nv12&&i==1?2:1);
      if(!i)plane.bytes[offset]=static_cast<std::uint8_t>(16+(x*17+y*11)%220);
      else {plane.bytes[offset]=static_cast<std::uint8_t>((i==1?76:194)+(x+y)%20);if(nv12)plane.bytes[offset+1]=static_cast<std::uint8_t>(194+(x+y)%20);}
    }
  }
  return frame;
}
int main() {
  try {
#ifdef _WIN32
    _putenv_s("AUROREENGINE_VULKAN_VALIDATION","1");
#else
    setenv("AUROREENGINE_VULKAN_VALIDATION","1",1);
#endif
    auroreengine::window_config config;config.name="openxmb-video-texture-gpu";config.headless=true;config.width=32;config.height=32;
    config.headless_frames=1;config.headless_output_dir.clear();config.sampleCount=auroreengine::rhi::SampleCount::e1;
    auroreengine::window window{config};window.init();
    auto& device=window.rhi();
    const auto native_device=window.device.get();
    auto pool=native_device.createCommandPoolUnique(vk::CommandPoolCreateInfo(vk::CommandPoolCreateFlagBits::eResetCommandBuffer,
      window.queueFamilyIndices.graphicsFamily.value()));
    const auto command=native_device.allocateCommandBuffers(vk::CommandBufferAllocateInfo(pool.get(),vk::CommandBufferLevel::ePrimary,1))[0];
    const auto wait=[&]{native_device.waitIdle();};
    render::video_texture texture(device,true,wait);
    render::video_texture fallback(device,false,wait);
    int cases=0;
    const auto run=[&](render::video_texture& upload,const video::frame& frame,bool recycle_slot=true) {
      const auto size=static_cast<std::size_t>(frame.width)*frame.height*4;
      auto read=device.create_buffer(size,rhi::BufferUsage::TransferDst,rhi::MemoryHint::GpuToCpu,"Video Readback");
      // Like the window loop: a slot is recycled only once its work is done.
      if(recycle_slot) device.begin_frame(0);
      command.reset();command.begin(vk::CommandBufferBeginInfo(vk::CommandBufferUsageFlagBits::eOneTimeSubmit));
      auto list=rhi::interop::wrap_commands(device,command);
      check(upload.upload(list,cases%3,3,frame),"Upload rejected frame");check(bool(upload.texture()),"Missing sampling view");
      list.read_back(upload.target(),read);
      command.end();window.graphicsQueue.submit(vk::SubmitInfo({},{},command));window.graphicsQueue.waitIdle();
      read.invalidate();
      const auto* actual=reinterpret_cast<const std::uint8_t*>(read.bytes().data());
      const auto expected=render::video_detail::rgba_fallback(frame);
      for(std::size_t i=0;i<size;++i) if(std::abs(int(actual[i])-int(expected[i]))>1)throw std::runtime_error("GPU conversion differs at byte "+std::to_string(i)+": "+std::to_string(actual[i])+" versus "+std::to_string(expected[i]));
      ++cases;
    };
    for(auto matrix:{video::color_matrix::bt601,video::color_matrix::bt709,video::color_matrix::bt2020})for(bool full:{false,true})for(bool nv12:{false,true}) {
      auto frame=fixture(17,19,nv12,matrix,full);run(texture,frame);run(texture,frame);run(fallback,frame);
    }
    auto small=fixture(5,3,false,video::color_matrix::bt709,false);run(texture,small);
    auto rgba=small;rgba.format=video::pixel_format::rgba;rgba.rgba=render::video_detail::rgba_fallback(small);run(texture,rgba);
    run(texture,fixture(7,5,true,video::color_matrix::bt2020,true));
    check(texture.stats().gpu_frames==26&&texture.stats().rgba_frames==1,"GPU/fallback path statistics wrong");
    check(fallback.stats().cpu_fallback_frames==12,"CPU native fallback did not run");
    // Three submitted frames share plane/output images but keep separate
    // staging slots; synchronization validation checks the producer hazards.
    const auto asynchronous=native_device.allocateCommandBuffers(vk::CommandBufferAllocateInfo(pool.get(),vk::CommandBufferLevel::ePrimary,3));
    const auto concurrent=fixture(7,5,true,video::color_matrix::bt2020,true);
    device.begin_frame(0);
    for(int i=0;i<3;++i) {
      asynchronous[i].begin(vk::CommandBufferBeginInfo(vk::CommandBufferUsageFlagBits::eOneTimeSubmit));
      auto list=rhi::interop::wrap_commands(device,asynchronous[i]);
      check(texture.upload(list,i,3,concurrent),"In-flight slot upload failed");
      asynchronous[i].end();window.graphicsQueue.submit(vk::SubmitInfo({},{},asynchronous[i]));++cases;
    }
    // Reconfiguration must wait for all three submissions before releasing.
    const auto large=fixture(1920,1080,false,video::color_matrix::bt709,false);
    auto before=texture.stats().uploaded_bytes;run(texture,large,false);
    const auto native_bytes=texture.stats().uploaded_bytes-before;
    auto large_rgba=large;large_rgba.rgba=render::video_detail::rgba_fallback(large);large_rgba.format=video::pixel_format::rgba;
    before=texture.stats().uploaded_bytes;run(texture,large_rgba);
    const auto rgba_bytes=texture.stats().uploaded_bytes-before;
    check(native_bytes==3110400&&rgba_bytes==8294400,"1080p upload byte reduction wrong");
    std::cout<<"1080p transfer bytes: native="<<native_bytes<<" RGBA="<<rgba_bytes<<" (62.5% fewer bytes)\n";
    std::cout<<"video_texture_gpu_tests: "<<cases<<" real GPU upload/readback cases passed (601/709/2020, full/limited, planar/NV12, odd/padded planes, reuse/reconfigure, RGBA and CPU fallback)\n";
    texture.reset();fallback.reset();window.waitIdle();
    const auto errors=auroreengine::vulkan_validation_errors();
    std::cout<<"Vulkan validation errors: "<<errors<<'\n';
    check(errors==0,"Vulkan validation reported errors");
    return 0;
  }catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
}
