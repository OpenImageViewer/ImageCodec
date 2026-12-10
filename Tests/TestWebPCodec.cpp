#include <catch2/catch_test_macros.hpp>
#include <ImageLoader.h>
#include "../Codecs/CodecWebP/Source/CodecWebP.h"

#include <array>
#include <bit>
#include <cstdint>
#include <limits>

namespace
{
    IMCodec::ImageSharedPtr MakeImage(IMCodec::TexelFormat format)
    {
        auto item            = std::make_shared<IMCodec::ImageItem>();
        const bool alpha     = format == IMCodec::TexelFormat::I_R8_G8_B8_A8 ||
                               format == IMCodec::TexelFormat::I_B8_G8_R8_A8;
        const auto pixelSize = alpha ? 4u : 3u;
        item->descriptor     = {.width                   = 2,
                                .height                  = 2,
                                .rowPitchInBytes         = 2 * pixelSize + 3,
                                .texelFormatDecompressed = format};
        item->data.Allocate(item->descriptor.rowPitchInBytes * item->descriptor.height);
        const std::array<uint8_t, 16> colors{255, 20, 10, 128, 0, 255, 50, 255, 40, 60, 200, 64, 200, 120, 30, 192};
        for (uint32_t y = 0; y < 2; ++y)
            for (uint32_t x = 0; x < 2; ++x)
            {
                auto* pixel = reinterpret_cast<uint8_t*>(item->data.data() + y * item->descriptor.rowPitchInBytes +
                                                         x * pixelSize);
                const auto colorOffset = (y * 2 + x) * 4;
                pixel[0]               = colors[colorOffset];
                pixel[1]               = colors[colorOffset + 1];
                pixel[2]               = colors[colorOffset + 2];
                if (alpha)
                    pixel[3] = colors[colorOffset + 3];
            }
        return std::make_shared<IMCodec::Image>(item, IMCodec::ImageItemType::Unknown);
    }
}  // namespace

TEST_CASE("WebP advertises advanced encoding options", "[WebP]")
{
    IMCodec::CodecWebP codec;
    IMCodec::ListParameterDescriptors descriptors;
    REQUIRE(codec.GetEncoderParameters(descriptors) == IMCodec::ImageResult::Success);
    REQUIRE(descriptors.size() == 8);
    CHECK(descriptors.front().name == LLUTILS_TEXT("quality"));
    CHECK(descriptors.front().defaultValue == LLUTILS_TEXT("75"));
    CHECK(descriptors[5].choices.size() == 3);
}

TEST_CASE("WebP encodes RGB and alpha pixel channel orders with parameters", "[WebP]")
{
    IMCodec::CodecWebP codec;
    const std::array formats{IMCodec::TexelFormat::I_R8_G8_B8, IMCodec::TexelFormat::I_B8_G8_R8,
                             IMCodec::TexelFormat::I_R8_G8_B8_A8, IMCodec::TexelFormat::I_B8_G8_R8_A8};
    for (const auto format : formats)
    {
        CAPTURE(std::to_underlying(format));
        const auto image = MakeImage(format);
        IMCodec::Parameters parameters;
        parameters.SetCustom(LLUTILS_TEXT("quality"), 90.0);
        parameters.SetCustom(LLUTILS_TEXT("lossless"), true);
        parameters.SetCustom(LLUTILS_TEXT("method"), 6);
        parameters.SetCustom(LLUTILS_TEXT("image_hint"), IMCodec::string_type{LLUTILS_TEXT("graph")});
        LLUtils::Buffer encoded;
        REQUIRE(codec.Encode(image, parameters, encoded) == IMCodec::ImageResult::Success);
        int width  = 0;
        int height = 0;
        REQUIRE(WebPGetInfo(reinterpret_cast<const uint8_t*>(encoded.data()), encoded.size(), &width, &height));
        CHECK(width == 2);
        CHECK(height == 2);
    }
}

TEST_CASE("WebP rejects invalid encoder parameters", "[WebP]")
{
    IMCodec::CodecWebP codec;
    const auto image = MakeImage(IMCodec::TexelFormat::I_R8_G8_B8);
    IMCodec::Parameters parameters;
    parameters.SetCustom(LLUTILS_TEXT("quality"), 101.0);
    LLUtils::Buffer encoded;
    CHECK(codec.Encode(image, parameters, encoded) == IMCodec::ImageResult::BadParameters);

    parameters.SetCustom(LLUTILS_TEXT("quality"), 80.0);
    parameters.SetCustom(LLUTILS_TEXT("method"), 7);
    CHECK(codec.Encode(image, parameters, encoded) == IMCodec::ImageResult::BadParameters);

    parameters.SetCustom(LLUTILS_TEXT("method"), 4);
    parameters.SetCustom(LLUTILS_TEXT("quality"), std::bit_cast<double>(uint64_t{0x7ff8000000000000}));
    CHECK(codec.Encode(image, parameters, encoded) == IMCodec::ImageResult::BadParameters);
}

TEST_CASE("ImageLoader selects the WebP encoder and forwards its parameters", "[WebP]")
{
    IMCodec::ImageLoader loader;
    IMCodec::ListParameterDescriptors descriptors;
    REQUIRE(loader.GetEncoderParameters(LLUTILS_TEXT("webp"), descriptors) == IMCodec::ImageResult::Success);
    REQUIRE_FALSE(descriptors.empty());

    IMCodec::Parameters parameters;
    parameters.SetCustom(LLUTILS_TEXT("quality"), 65.0);
    LLUtils::Buffer encoded;
    CHECK(loader.Encode(MakeImage(IMCodec::TexelFormat::I_R8_G8_B8), LLUTILS_TEXT("webp"), parameters, encoded) ==
          IMCodec::ImageResult::Success);
    CHECK(encoded.size() > 0);
}
