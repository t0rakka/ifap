#include "image_badges.hpp"
#include <mango/core/print.hpp>

namespace ifap
{
    using namespace mango;
    using namespace mango::image;

    static std::string blockName(u32 compression)
    {
        using T = TextureCompression;
        switch (compression)
        {
            case T::BC1_UNORM: case T::BC1_UNORM_SRGB:
            case T::BC1_UNORM_ALPHA: case T::BC1_UNORM_ALPHA_SRGB: return "BC1";
            case T::BC2_UNORM: case T::BC2_UNORM_SRGB: return "BC2";
            case T::BC3_UNORM: case T::BC3_UNORM_SRGB: return "BC3";
            case T::BC4_UNORM: case T::BC4_SNORM: return "BC4";
            case T::BC5_UNORM: case T::BC5_SNORM: return "BC5";
            case T::BC6H_UF16: case T::BC6H_SF16: return "BC6H";
            case T::BC7_UNORM: case T::BC7_UNORM_SRGB: return "BC7";
            case T::ETC1_RGB: return "ETC1";
            case T::ETC2_RGB: case T::ETC2_SRGB: return "ETC2 RGB";
            case T::ETC2_RGB_ALPHA1: case T::ETC2_SRGB_ALPHA1: return "ETC2 RGB+A1";
            case T::ETC2_RGBA: case T::ETC2_SRGB_ALPHA8: return "ETC2 RGBA";
            case T::EAC_R11: case T::EAC_SIGNED_R11: return "EAC R11";
            case T::EAC_RG11: case T::EAC_SIGNED_RG11: return "EAC RG11";
        }
        switch (compression & 0xff)
        {
            case T::ASTC:
            {
                const T format(compression);
                return fmt::format("ASTC {}×{}", format.width, format.height);
            }
            case T::PVRTC1: case T::PVRTC_EXT: return "PVRTC";
            case T::PVRTC2: return "PVRTC2";
            case T::ATC: return "ATC";
            case T::AMD_3DC: return "3Dc";
            case T::LATC: return "LATC";
            case T::FXT1: return "FXT1";
            default: return {};
        }
    }

    ImageBadges imageBadges(const ImageInspect& details, const vulkan::TextureReport* report)
    {
        const auto& header = details.header;
        const u32 compression = report ? report->block_compression : header.compression;
        ImageBadges badges;
        // A matching sRGB profile can be present without requiring conversion.
        badges.icc = details.icc || (report && report->icc_present);
        badges.blocks = blockName(compression);
        if (badges.blocks.empty())
        {
            if (header.supercompression & SUPERCOMPRESS_BASISU_ETC1S)
                badges.blocks = "Basis ETC1S";
            else if (header.supercompression & (SUPERCOMPRESS_BASISU_UASTC | SUPERCOMPRESS_BASISU_UASTC_HDR))
                badges.blocks = "Basis UASTC";
        }
        // An idle CPU thumbnail cannot predict the eventual sampling path.
        if (report && !badges.blocks.empty())
            badges.blocks += report->path == vulkan::TextureDecodePath::Upload ? " (Hardware)" : " (RGBA)";

        if ((report && report->ultrahdr) || (details.format == "JPEG" && header.format.isFloat()))
            badges.hdr = "Ultra HDR JPEG";
        else if (details.encoding.find("gain map") != std::string::npos)
            badges.hdr = details.format + " gain map";
        else if (header.color.transfer == TransferFunction::PQ || header.color.transfer == TransferFunction::HLG)
            badges.hdr = details.format + (header.color.transfer == TransferFunction::PQ ? " PQ" : " HLG");
        else if ((compression & TextureCompression::FLOAT) || (header.supercompression & SUPERCOMPRESS_BASISU_UASTC_HDR))
            badges.hdr = "Linear HDR";
        else if (badges.blocks.empty() && (report ? report->hdr : header.format.isFloat()))
            badges.hdr = details.format.empty() ? "Float HDR" : details.format;
        return badges;
    }
}
