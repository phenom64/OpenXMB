/* This file is a part of the OpenXMB desktop experience project.
 * Copyright (C) 2025-2026 Syndromatic Ltd. All rights reserved
 * Designed by Kavish Krishnakumar in Manchester.
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

// Decodes JPEG, PNG and WebP straight to the size they are shown at, so a
// 24 megapixel photo never sits in memory at full size: JPEG decodes at 1/2,
// 1/4 or 1/8 scale, PNG streams row by row into a box filter, WebP scales in
// its decoder. Anything these cannot handle returns nothing and the caller
// falls back to SDL_image.

#include "scaled_decode.hpp"

#include <algorithm>
#include <cmath>
#include <csetjmp>
#include <cstdio>
#include <cstring>
#include <optional>

#if OPENXMB_PHOTOS_LIBJPEG
#include <jpeglib.h>
#endif
#if OPENXMB_PHOTOS_LIBPNG
#include <png.h>
#endif
#if OPENXMB_PHOTOS_LIBWEBP
#include <webp/decode.h>
#endif

namespace openxmb::photos::detail {
namespace {
std::uint32_t big32(const std::uint8_t* p) {return std::uint32_t(p[0])<<24|std::uint32_t(p[1])<<16|std::uint32_t(p[2])<<8|p[3];}
std::uint32_t little16(const std::uint8_t* p) {return std::uint32_t(p[0])|std::uint32_t(p[1])<<8;}
std::int32_t little32(const std::uint8_t* p) {return static_cast<std::int32_t>(std::uint32_t(p[0])|std::uint32_t(p[1])<<8|std::uint32_t(p[2])<<16|std::uint32_t(p[3])<<24);}
bool starts(std::span<const std::uint8_t> bytes,std::string_view magic,std::size_t at=0) {
    return bytes.size()>=at+magic.size()&&std::memcmp(bytes.data()+at,magic.data(),magic.size())==0;
}
bool is_jpeg(std::span<const std::uint8_t> bytes) {return starts(bytes,"\xff\xd8\xff");}
bool is_png(std::span<const std::uint8_t> bytes) {return starts(bytes,"\x89PNG\r\n\x1a\n");}
bool is_webp(std::span<const std::uint8_t> bytes) {return starts(bytes,"RIFF")&&starts(bytes,"WEBP",8);}

// Averages each block of source pixels into one output pixel as rows arrive,
// holding one output row of sums rather than the source image.
class Reducer {
public:
    Reducer(int source_width,int source_height,int width,int height)
        : source_height_(source_height),height_(height),
          image_{width,height,std::vector<std::uint8_t>(static_cast<std::size_t>(width)*height*4)},
          column_(source_width),sums_(static_cast<std::size_t>(width)*4),counts_(width) {
        for(int x=0;x<source_width;++x)column_[x]=static_cast<int>(static_cast<std::int64_t>(x)*width/source_width);
    }
    void row(const std::uint8_t* rgba,int y) {
        const int target=static_cast<int>(static_cast<std::int64_t>(y)*height_/source_height_);
        if(target!=current_)flush(target);
        for(std::size_t x=0;x<column_.size();++x) {
            auto* sum=&sums_[static_cast<std::size_t>(column_[x])*4];
            for(int c=0;c<4;++c)sum[c]+=rgba[x*4+c];
            ++counts_[column_[x]];
        }
    }
    Bitmap finish() {flush(current_+1);return std::move(image_);}
private:
    void flush(int next) {
        if(current_>=0&&current_<height_) {
            auto* out=&image_.rgba[static_cast<std::size_t>(current_)*image_.width*4];
            for(int x=0;x<image_.width;++x) {
                const auto count=std::max<std::uint32_t>(counts_[x],1);
                for(int c=0;c<4;++c)out[x*4+c]=static_cast<std::uint8_t>((sums_[static_cast<std::size_t>(x)*4+c]+count/2)/count);
            }
        }
        std::fill(sums_.begin(),sums_.end(),0u);std::fill(counts_.begin(),counts_.end(),0u);
        current_=next;
    }
    int source_height_,height_,current_{0};
    Bitmap image_;
    std::vector<int> column_;
    std::vector<std::uint32_t> sums_,counts_;
};

#if OPENXMB_PHOTOS_LIBJPEG
struct JpegFailure {jpeg_error_mgr manager;std::jmp_buf jump;};
void jpeg_fail(j_common_ptr info) {std::longjmp(reinterpret_cast<JpegFailure*>(info->err)->jump,1);}
void jpeg_quiet(j_common_ptr,int) {}

// Every C++ object lives outside the setjmp region so a libjpeg error never
// skips a destructor.
Decoded jpeg(std::span<const std::uint8_t> bytes,int edge,std::uint64_t limit) {
    jpeg_decompress_struct info{};
    JpegFailure failure{};
    std::optional<Reducer> reducer;
    std::vector<std::uint8_t> row,rgba;
    Decoded result{};
    info.err=jpeg_std_error(&failure.manager);
    failure.manager.error_exit=jpeg_fail;failure.manager.emit_message=jpeg_quiet;
    if(setjmp(failure.jump)) {jpeg_destroy_decompress(&info);return {};}
    jpeg_create_decompress(&info);
    jpeg_mem_src(&info,bytes.data(),static_cast<unsigned long>(bytes.size()));
    if(jpeg_read_header(&info,TRUE)!=JPEG_HEADER_OK) {jpeg_destroy_decompress(&info);return {};}
    result.source_width=static_cast<int>(info.image_width);result.source_height=static_cast<int>(info.image_height);
    if(result.source_width<=0||result.source_height<=0||static_cast<std::uint64_t>(result.source_width)*result.source_height>limit) {
        jpeg_destroy_decompress(&info);result.too_large=true;return result;
    }
    // CMYK and YCCK files keep SDL_image's handling.
    if(info.jpeg_color_space==JCS_CMYK||info.jpeg_color_space==JCS_YCCK) {jpeg_destroy_decompress(&info);return {};}
    const auto [width,height]=fit(result.source_width,result.source_height,edge);
    const int longest=std::max(result.source_width,result.source_height);
    unsigned denominator=1;
    for(unsigned d:{8u,4u,2u})
        if(edge>0&&(longest+static_cast<int>(d)-1)/static_cast<int>(d)>=edge) {denominator=d;break;}
    info.scale_num=1;info.scale_denom=denominator;
    info.out_color_space=JCS_RGB;
    info.dct_method=JDCT_ISLOW;
    jpeg_start_decompress(&info);
    const int out_width=static_cast<int>(info.output_width),out_height=static_cast<int>(info.output_height);
    reducer.emplace(out_width,out_height,std::min(width,out_width),std::min(height,out_height));
    row.resize(static_cast<std::size_t>(out_width)*3);rgba.resize(static_cast<std::size_t>(out_width)*4);
    while(info.output_scanline<info.output_height) {
        const int y=static_cast<int>(info.output_scanline);
        JSAMPROW rows[]{row.data()};
        jpeg_read_scanlines(&info,rows,1);
        for(int x=0;x<out_width;++x) {
            rgba[x*4]=row[x*3];rgba[x*4+1]=row[x*3+1];rgba[x*4+2]=row[x*3+2];rgba[x*4+3]=255;
        }
        reducer->row(rgba.data(),y);
    }
    jpeg_finish_decompress(&info);
    jpeg_destroy_decompress(&info);
    result.image=reducer->finish();
    return result;
}
#endif

#if OPENXMB_PHOTOS_LIBPNG
struct PngSource {std::span<const std::uint8_t> bytes;std::size_t at;};
void png_source(png_structp png,png_bytep out,png_size_t size) {
    auto* source=static_cast<PngSource*>(png_get_io_ptr(png));
    if(size>source->bytes.size()-source->at)png_error(png,"truncated");
    std::memcpy(out,source->bytes.data()+source->at,size);source->at+=size;
}
// libpng's error handler must not return: jump straight back to the decoder.
[[noreturn]] void png_fail(png_structp png,png_const_charp) {png_longjmp(png,1);}
void png_quiet(png_structp,png_const_charp) {}

Decoded png(std::span<const std::uint8_t> bytes,int edge,std::uint64_t limit) {
    PngSource source{bytes,0};
    std::optional<Reducer> reducer;
    std::vector<std::uint8_t> row;
    Decoded result{};
    png_structp png=png_create_read_struct(PNG_LIBPNG_VER_STRING,nullptr,png_fail,png_quiet);
    if(!png)return {};
    png_infop info=png_create_info_struct(png);
    if(!info) {png_destroy_read_struct(&png,nullptr,nullptr);return {};}
    if(setjmp(png_jmpbuf(png))) {png_destroy_read_struct(&png,&info,nullptr);return {};}
    png_set_read_fn(png,&source,png_source);
    png_read_info(png,info);
    result.source_width=static_cast<int>(png_get_image_width(png,info));
    result.source_height=static_cast<int>(png_get_image_height(png,info));
    if(result.source_width<=0||result.source_height<=0||static_cast<std::uint64_t>(result.source_width)*result.source_height>limit) {
        png_destroy_read_struct(&png,&info,nullptr);result.too_large=true;return result;
    }
    // Interlaced images only resolve on the last pass, so they cannot stream.
    if(png_get_interlace_type(png,info)!=PNG_INTERLACE_NONE) {png_destroy_read_struct(&png,&info,nullptr);return {};}
    png_set_expand(png);
    png_set_strip_16(png);
    png_set_gray_to_rgb(png);
    png_set_add_alpha(png,0xff,PNG_FILLER_AFTER);
    png_read_update_info(png,info);
    if(png_get_rowbytes(png,info)!=static_cast<png_size_t>(result.source_width)*4) {png_destroy_read_struct(&png,&info,nullptr);return {};}
    const auto [width,height]=fit(result.source_width,result.source_height,edge);
    reducer.emplace(result.source_width,result.source_height,width,height);
    row.resize(static_cast<std::size_t>(result.source_width)*4);
    for(int y=0;y<result.source_height;++y) {png_read_row(png,row.data(),nullptr);reducer->row(row.data(),y);}
    png_destroy_read_struct(&png,&info,nullptr);
    result.image=reducer->finish();
    return result;
}
#endif

#if OPENXMB_PHOTOS_LIBWEBP
Decoded webp(std::span<const std::uint8_t> bytes,int edge,std::uint64_t limit) {
    WebPDecoderConfig config;
    if(!WebPInitDecoderConfig(&config)||WebPGetFeatures(bytes.data(),bytes.size(),&config.input)!=VP8_STATUS_OK)return {};
    if(config.input.has_animation)return {};
    Decoded result{};
    result.source_width=config.input.width;result.source_height=config.input.height;
    if(result.source_width<=0||result.source_height<=0||static_cast<std::uint64_t>(result.source_width)*result.source_height>limit) {
        result.too_large=true;return result;
    }
    const auto [width,height]=fit(result.source_width,result.source_height,edge);
    Bitmap image{width,height,std::vector<std::uint8_t>(static_cast<std::size_t>(width)*height*4)};
    if(width!=result.source_width||height!=result.source_height) {
        config.options.use_scaling=1;config.options.scaled_width=width;config.options.scaled_height=height;
    }
    config.output.colorspace=MODE_RGBA;
    config.output.is_external_memory=1;
    config.output.u.RGBA.rgba=image.rgba.data();
    config.output.u.RGBA.stride=width*4;
    config.output.u.RGBA.size=image.rgba.size();
    const auto status=WebPDecode(bytes.data(),bytes.size(),&config);
    WebPFreeDecBuffer(&config.output);
    if(status!=VP8_STATUS_OK)return {};
    result.image=std::move(image);
    return result;
}
#endif
}

std::pair<int,int> fit(int width,int height,int edge) {
    if(edge<=0||std::max(width,height)<=edge)return {width,height};
    const double factor=static_cast<double>(edge)/std::max(width,height);
    return {std::max(1,static_cast<int>(std::lround(width*factor))),std::max(1,static_cast<int>(std::lround(height*factor)))};
}

std::optional<std::pair<int,int>> header_size(std::span<const std::uint8_t> bytes) {
    if(is_png(bytes)&&bytes.size()>=24&&starts(bytes,"IHDR",12))
        return std::pair{static_cast<int>(big32(&bytes[16])),static_cast<int>(big32(&bytes[20]))};
    if((starts(bytes,"GIF87a")||starts(bytes,"GIF89a"))&&bytes.size()>=10)
        return std::pair{static_cast<int>(little16(&bytes[6])),static_cast<int>(little16(&bytes[8]))};
    if(starts(bytes,"BM")&&bytes.size()>=26&&little32(&bytes[14])>=40)
        return std::pair{std::abs(little32(&bytes[18])),std::abs(little32(&bytes[22]))};
#if OPENXMB_PHOTOS_LIBWEBP
    if(is_webp(bytes)) {
        int width{},height{};
        if(WebPGetInfo(bytes.data(),bytes.size(),&width,&height))return std::pair{width,height};
    }
#endif
#if OPENXMB_PHOTOS_LIBJPEG
    if(is_jpeg(bytes)) {
        // Walk the markers to the frame header without decoding anything.
        std::size_t at=2;
        while(at+9<bytes.size()) {
            if(bytes[at]!=0xff)return std::nullopt;
            const auto marker=bytes[at+1];
            if(marker==0xff) {++at;continue;}
            const std::size_t length=std::size_t(bytes[at+2])<<8|bytes[at+3];
            const bool frame=marker>=0xc0&&marker<=0xcf&&marker!=0xc4&&marker!=0xc8&&marker!=0xcc;
            if(frame)return std::pair{static_cast<int>(std::size_t(bytes[at+7])<<8|bytes[at+8]),static_cast<int>(std::size_t(bytes[at+5])<<8|bytes[at+6])};
            if(marker==0xda||marker==0xd9||length<2)return std::nullopt;
            at+=2+length;
        }
    }
#endif
    return std::nullopt;
}

Decoded decode_scaled(std::span<const std::uint8_t> bytes,int edge,std::uint64_t limit) {
#if OPENXMB_PHOTOS_LIBJPEG
    if(is_jpeg(bytes))return jpeg(bytes,edge,limit);
#endif
#if OPENXMB_PHOTOS_LIBPNG
    if(is_png(bytes))return png(bytes,edge,limit);
#endif
#if OPENXMB_PHOTOS_LIBWEBP
    if(is_webp(bytes))return webp(bytes,edge,limit);
#endif
    static_cast<void>(bytes);static_cast<void>(edge);static_cast<void>(limit);
    return {};
}
}
