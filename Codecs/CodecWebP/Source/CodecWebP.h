#pragma once
#include <Image.h>
#include <IImagePlugin.h>
#include <LLUtils/Warnings.h>
#include <bit>
#include <cstdint>
#include <limits>
#include <memory>
LLUTILS_DISABLE_WARNING_PUSH
LLUTILS_DISABLE_WARNING_SEMICOLON_OUTSIDE_FUNCTION
#include <webp/decode.h>
#include <webp/demux.h>
#include <webp/encode.h>

LLUTILS_DISABLE_WARNING_POP
namespace IMCodec
{
    class CodecWebP : public IImagePlugin
    {
      public:

        const PluginProperties& GetPluginProperties() override
        {
            static PluginProperties pluginProperties = {
                // {3DEF6662-48D7-4D61-9D96-C15FEDA9E4F4}
                {0x3def6662, 0x48d7, 0x4d61, {0x9d, 0x96, 0xc1, 0x5f, 0xed, 0xa9, 0xe4, 0xf4}},
                CodecCapabilities::Decode | CodecCapabilities::Encode,
                LLUTILS_TEXT("WebP Codec"),
                {{{LLUTILS_TEXT("WebP image file")}, {LLUTILS_TEXT("webp")}}}

            };
            return pluginProperties;
        }

        ImageResult Decode(const std::byte* buffer, std::size_t size, [[maybe_unused]] ImageLoadFlags loadFlags,
                           const Parameters& params, ImageSharedPtr& out_image) override
        {
            ImageResult result = ImageResult::UnknownError;

            WebPData webp_data{reinterpret_cast<const uint8_t*>(buffer), size};

            WebPAnimDecoder* dec = WebPAnimDecoderNew(&webp_data, nullptr);
            struct AnimDecoderDeletor
            {
                WebPAnimDecoder* decoder;
                ~AnimDecoderDeletor() { WebPAnimDecoderDelete(decoder); }

            } deletor{dec};

            if (dec != nullptr)
            {
                WebPAnimInfo animInfo;
                if (!WebPAnimDecoderGetInfo(dec, &animInfo))
                    LL_EXCEPTION(LLUtils::Exception::ErrorCode::InvalidState, "Could not create WebP animation info");

                const auto totalFrames = animInfo.frame_count;

                if (totalFrames > 1)
                {
                    // Decode an animation
                    constexpr auto numChannels = 4;

                    auto canvasWidth  = animInfo.canvas_width;
                    auto canvasHeight = animInfo.canvas_height;

                    const auto frameSizeInBytes = canvasWidth * canvasHeight * numChannels;

                    auto imageItem      = std::make_shared<ImageItem>();
                    imageItem->itemType = ImageItemType::Container;
                    out_image           = std::make_shared<Image>(imageItem, ImageItemType::AnimationFrame);
                    out_image->SetNumSubImages(totalFrames);

                    int frameIndex    = 0;
                    int lastTimeStamp = 0;

                    while (WebPAnimDecoderHasMoreFrames(dec))
                    {
                        uint8_t* frame_rgba;
                        int timestamp;
                        if (!WebPAnimDecoderGetNext(dec, &frame_rgba, &timestamp))
                            LL_EXCEPTION(LLUtils::Exception::ErrorCode::InvalidState, "Could not decode WebP frame");

                        auto frameImageItem      = std::make_shared<ImageItem>();
                        frameImageItem->itemType = ImageItemType::Image;
                        frameImageItem->data.Allocate(frameSizeInBytes);
                        frameImageItem->data.Write(reinterpret_cast<const std::byte*>(frame_rgba), 0, frameSizeInBytes);
                        frameImageItem->animationData.delayMilliseconds    = timestamp - lastTimeStamp;
                        frameImageItem->descriptor.height                  = canvasHeight;
                        frameImageItem->descriptor.width                   = canvasWidth;
                        frameImageItem->descriptor.texelFormatDecompressed = TexelFormat::I_R8_G8_B8_A8;
                        frameImageItem->descriptor.texelFormatStorage      = TexelFormat::I_R8_G8_B8_A8;
                        frameImageItem->descriptor.rowPitchInBytes =
                            frameImageItem->descriptor.width *
                            GetTexelFormatSize(frameImageItem->descriptor.texelFormatDecompressed) / CHAR_BIT;
                        out_image->SetSubImage(frameIndex,
                                               std::make_shared<Image>(frameImageItem, ImageItemType::Unknown));
                        lastTimeStamp = timestamp;
                        frameIndex++;
                    }
                    result = ImageResult::Success;
                }
                else
                {
                    // Decode an Image
                    int width;
                    int height;
                    if (WebPGetInfo(reinterpret_cast<const std::uint8_t*>(buffer), size, &width, &height) != 0)
                    {
                        const size_t decodedBufferSize = width * height * 4;
                        LLUtils::Buffer decodedBuffer(decodedBufferSize);

                        if (WebPDecodeBGRAInto(reinterpret_cast<const std::uint8_t*>(buffer), size,
                                               reinterpret_cast<uint8_t*>(decodedBuffer.data()), decodedBufferSize,
                                               width * 4) != nullptr)
                        {
                            auto imageItem                                = std::make_shared<ImageItem>();
                            imageItem->itemType                           = ImageItemType::Image;
                            imageItem->descriptor.height                  = height;
                            imageItem->descriptor.width                   = width;
                            imageItem->descriptor.rowPitchInBytes         = width * 4;
                            imageItem->descriptor.texelFormatStorage      = TexelFormat::I_B8_G8_R8_A8;
                            imageItem->descriptor.texelFormatDecompressed = TexelFormat::I_B8_G8_R8_A8;
                            imageItem->data                               = std::move(decodedBuffer);
                            out_image = std::make_shared<Image>(imageItem, ImageItemType::Unknown);
                            result    = ImageResult::Success;
                        }
                    }
                }
            }

            return result;
        }

        ImageResult Encode(const ImageSharedPtr& image, const Parameters& params,
                           LLUtils::Buffer& encodedBuffer) override
        {
            // Import through WebPPicture so the full encoder configuration applies while source pitch and channel
            // order remain explicit.
            if (!image)
                return ImageResult::BadParameters;
            if (image->GetImageItem()->colorInfo.RequiresTransferBakeForEncoding())
                return ImageResult::FormatNotSupported;

            const auto format   = image->GetTexelFormat();
            const bool hasAlpha = format == TexelFormat::I_R8_G8_B8_A8 || format == TexelFormat::I_B8_G8_R8_A8;
            const bool isBgr    = format == TexelFormat::I_B8_G8_R8 || format == TexelFormat::I_B8_G8_R8_A8;
            if (format != TexelFormat::I_R8_G8_B8 && format != TexelFormat::I_R8_G8_B8_A8 &&
                format != TexelFormat::I_B8_G8_R8 && format != TexelFormat::I_B8_G8_R8_A8)
                return ImageResult::FormatNotSupported;

            const auto width       = image->GetWidth();
            const auto height      = image->GetHeight();
            const auto rowPitch    = image->GetRowPitchInBytes();
            const uint64_t rowSize = static_cast<uint64_t>(width) * (hasAlpha ? 4 : 3);
            if (!width || !height || width > std::numeric_limits<int>::max() ||
                height > std::numeric_limits<int>::max() || rowPitch > std::numeric_limits<int>::max() ||
                rowPitch < rowSize || !image->GetBuffer() ||
                static_cast<uint64_t>(height - 1) * rowPitch + rowSize > image->GetImageItem()->data.size())
                return ImageResult::BadParameters;

            WebPConfig config{};
            WebPPicture picture{};
            WebPMemoryWriter writer{};
            if (!WebPConfigInit(&config) || !WebPPictureInit(&picture))
                return ImageResult::UnknownError;
            const std::unique_ptr<WebPPicture, void (*)(WebPPicture*)> pictureOwner(&picture, [](WebPPicture* value)
                                                                                    { WebPPictureFree(value); });
            WebPMemoryWriterInit(&writer);
            const std::unique_ptr<WebPMemoryWriter, void (*)(WebPMemoryWriter*)> writerOwner(
                &writer, [](WebPMemoryWriter* value) { WebPMemoryWriterClear(value); });
            picture.width      = static_cast<int>(width);
            picture.height     = static_cast<int>(height);
            picture.use_argb   = 1;
            picture.writer     = WebPMemoryWrite;
            picture.custom_ptr = &writer;

            const auto readDouble = [&](const char_type* name, double minimum, double maximum, double& value) -> bool
            {
                if (const auto* parameter = params.GetCustom(name))
                {
                    if (const auto* v = std::any_cast<double>(parameter))
                        value = *v;
                    else if (const auto* v = std::any_cast<int>(parameter))
                        value = *v;
                    else
                        return false;
                }
                static_assert(std::numeric_limits<double>::is_iec559 && sizeof(double) == sizeof(uint64_t));
                constexpr uint64_t exponentMask = 0x7ff0000000000000;
                const bool finite               = (std::bit_cast<uint64_t>(value) & exponentMask) != exponentMask;
                return finite && value >= minimum && value <= maximum;
            };
            const auto readInteger = [&](const char_type* name, int minimum, int maximum, int& value) -> bool
            {
                if (const auto* parameter = params.GetCustom(name))
                {
                    if (const auto* v = std::any_cast<int>(parameter))
                        value = *v;
                    else
                        return false;
                }
                return value >= minimum && value <= maximum;
            };
            const auto readBoolean = [&](const char_type* name, int& value) -> bool
            {
                if (const auto* parameter = params.GetCustom(name))
                {
                    if (const auto* v = std::any_cast<bool>(parameter))
                        value = *v ? 1 : 0;
                    else
                        return false;
                }
                return true;
            };

            double quality   = config.quality;
            int lossless     = config.lossless;
            int method       = config.method;
            int alphaQuality = config.alpha_quality;
            int nearLossless = config.near_lossless;
            int exact        = config.exact;
            int threads      = config.thread_level;
            if (!readDouble(LLUTILS_TEXT("quality"), 0, 100, quality) ||
                !readBoolean(LLUTILS_TEXT("lossless"), lossless) ||
                !readInteger(LLUTILS_TEXT("method"), 0, 6, method) ||
                !readInteger(LLUTILS_TEXT("alpha_quality"), 0, 100, alphaQuality) ||
                !readInteger(LLUTILS_TEXT("near_lossless"), 0, 100, nearLossless) ||
                !readBoolean(LLUTILS_TEXT("exact"), exact) || !readBoolean(LLUTILS_TEXT("thread_level"), threads))
                return ImageResult::BadParameters;

            if (const auto* parameter = params.GetCustom(LLUTILS_TEXT("image_hint")))
            {
                const auto* value = std::any_cast<string_type>(parameter);
                if (!value)
                    return ImageResult::BadParameters;
                if (*value == LLUTILS_TEXT("photo"))
                    config.image_hint = WEBP_HINT_PHOTO;
                else if (*value == LLUTILS_TEXT("graph"))
                    config.image_hint = WEBP_HINT_GRAPH;
                else if (*value == LLUTILS_TEXT("default"))
                    config.image_hint = WEBP_HINT_DEFAULT;
                else
                    return ImageResult::BadParameters;
            }
            config.quality       = static_cast<float>(quality);
            config.lossless      = lossless;
            config.method        = method;
            config.alpha_quality = alphaQuality;
            config.near_lossless = nearLossless;
            config.exact         = exact;
            config.thread_level  = threads;

            const auto* pixels  = reinterpret_cast<const uint8_t*>(image->GetBuffer());
            const bool imported = hasAlpha
                                      ? (isBgr ? WebPPictureImportBGRA(&picture, pixels, static_cast<int>(rowPitch))
                                               : WebPPictureImportRGBA(&picture, pixels, static_cast<int>(rowPitch)))
                                      : (isBgr ? WebPPictureImportBGR(&picture, pixels, static_cast<int>(rowPitch))
                                               : WebPPictureImportRGB(&picture, pixels, static_cast<int>(rowPitch)));
            const bool encoded  = imported && WebPValidateConfig(&config) && WebPEncode(&config, &picture);
            if (!encoded || !writer.mem || writer.size == 0)
                return ImageResult::UnknownError;
            LLUtils::Buffer result(writer.size);
            if (!result.data())
                return ImageResult::UnknownError;
            result.Write(reinterpret_cast<const std::byte*>(writer.mem), 0, writer.size);
            encodedBuffer = std::move(result);
            return ImageResult::Success;
        }

        ImageResult GetEncoderParameters(ListParameterDescriptors& out_encodeParameters) override
        {
            out_encodeParameters = {
                {LLUTILS_TEXT("quality"), LLUTILS_TEXT("double"), LLUTILS_TEXT("Quality"),
                 LLUTILS_TEXT("Higher values preserve more detail for lossy encoding."), LLUTILS_TEXT("75"),
                 LLUTILS_TEXT("0"), LLUTILS_TEXT("100")},
                {LLUTILS_TEXT("lossless"),
                 LLUTILS_TEXT("bool"),
                 LLUTILS_TEXT("Lossless"),
                 {},
                 LLUTILS_TEXT("false"),
                 {},
                 {}},
                {LLUTILS_TEXT("method"), LLUTILS_TEXT("integer"), LLUTILS_TEXT("Compression effort"),
                 LLUTILS_TEXT("Higher values trade speed for smaller files."), LLUTILS_TEXT("4"), LLUTILS_TEXT("0"),
                 LLUTILS_TEXT("6")},
                {LLUTILS_TEXT("alpha_quality"), LLUTILS_TEXT("integer"), LLUTILS_TEXT("Alpha quality"),
                 LLUTILS_TEXT("Quality of lossy transparency compression."), LLUTILS_TEXT("100"), LLUTILS_TEXT("0"),
                 LLUTILS_TEXT("100")},
                {LLUTILS_TEXT("near_lossless"), LLUTILS_TEXT("integer"), LLUTILS_TEXT("Near-lossless quality"),
                 LLUTILS_TEXT("Applies near-lossless preprocessing in lossless mode."), LLUTILS_TEXT("100"),
                 LLUTILS_TEXT("0"), LLUTILS_TEXT("100")},
                {LLUTILS_TEXT("image_hint"),
                 LLUTILS_TEXT("choice"),
                 LLUTILS_TEXT("Image hint"),
                 LLUTILS_TEXT("Hint for the image content."),
                 LLUTILS_TEXT("default"),
                 {},
                 {},
                 {{LLUTILS_TEXT("Default"), LLUTILS_TEXT("default")},
                  {LLUTILS_TEXT("Photo"), LLUTILS_TEXT("photo")},
                  {LLUTILS_TEXT("Graphics"), LLUTILS_TEXT("graph")}}},
                {LLUTILS_TEXT("exact"),
                 LLUTILS_TEXT("bool"),
                 LLUTILS_TEXT("Preserve transparent RGB"),
                 LLUTILS_TEXT("Preserves RGB values under fully transparent pixels."),
                 LLUTILS_TEXT("false"),
                 {},
                 {}},
                {LLUTILS_TEXT("thread_level"),
                 LLUTILS_TEXT("bool"),
                 LLUTILS_TEXT("Use threads"),
                 {},
                 LLUTILS_TEXT("false"),
                 {},
                 {}}};
            return ImageResult::Success;
        }
    };
}  // namespace IMCodec
