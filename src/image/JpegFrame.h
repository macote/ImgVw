#pragma once

#include "IccTransform.h"
#include "ImageFrame.h"
#include "ImageGeometry.h"
#include "ImgJPEGDecoder.h"

#include <functional>

// Decode an initialized JPEG to packed, top-down sRGB BGR pixels.
std::optional<ImageFrame> DecodeJpegFrame(ImgJPEGDecoder& decoder, ImageSize target,
                                          const std::function<IccTransform()>& fallback,
                                          ImgJPEGDecoder::ProgressCallback progress = nullptr, void* context = nullptr);
