#pragma once

#include <QVariantMap>

// The alpha channels that mpv does not bring out by itself. VP8, VP9 and HEVC keep theirs as a second video next to
// the first, and most decoders leave that one out without a word: those of the graphics card, and ffmpeg's own for
// VP8 and VP9.
enum class VideoAlpha {
    None, // or one that every decoder delivers, as with ProRes 4444
    Vp8,
    Vp9,
    Vp9Apart, // with its keyframes elsewhere than those of the picture
    Hevc,
    HevcPremultiplied, // the colours have been multiplied by it already, as Apple does
    HevcLost,          // still announced, but gone or out of reach: such a video was copied by ffmpeg or mkvmerge
};

// The mpv options for such a video: for the player as options of "loadfile", for a thumbnail on the command line.
// Not for others, as bringing out an alpha channel means decoding on the CPU.
inline QVariantMap mpvAlphaOptions(VideoAlpha alpha) {
    // A seek goes by the keyframes of the picture. Where the alpha channel has its own elsewhere, it would be wrong up
    // to the next one, or nothing would be shown. That is the rule with VP8 made by ffmpeg, which writes one every 128
    // pictures at least, hence the seconds to start ahead. The player fits them to the frame rate.
    switch(alpha) {
    case VideoAlpha::None:
        break;
    case VideoAlpha::Vp8:
        return {{"hwdec", "no"}, {"vd", "libvpx"}, {"hr-seek", "yes"}, {"hr-seek-demuxer-offset", "6"}};
    case VideoAlpha::Vp9:
        return {{"hwdec", "no"}, {"vd", "libvpx-vp9"}};
    case VideoAlpha::Vp9Apart:
        return {{"hwdec", "no"}, {"vd", "libvpx-vp9"}, {"hr-seek", "yes"}, {"hr-seek-demuxer-offset", "6"}};
    // Not every PC decodes two layers in 4K fast enough. Then the decoder may leave out pictures too, or the sound
    // would run away from them.
    case VideoAlpha::Hevc:
        return {{"hwdec", "no"}, {"framedrop", "decoder+vo"}};
    case VideoAlpha::HevcPremultiplied:
        return {{"hwdec", "no"}, {"framedrop", "decoder+vo"}, {"vf", "format:alpha=premul"}};
    case VideoAlpha::HevcLost:
        // ffmpeg's decoder takes the channel for empty, and nothing of the video would be seen. That of the graphics
        // card does not look at it, but not every PC has one, and then the channel has to go. This is ffmpeg's
        // filter and not mpv's own of that name, which would multiply the colours by the empty channel first. Out of
        // its list it takes the format that the video has, so what comes from the graphics card stays as it is.
        return {{"hwdec", "auto-copy-safe"},
                {"vf", "lavfi=[format=nv12|p010|yuv420p|yuv420p10|yuv422p|yuv422p10|yuv444p|yuv444p10]"}};
    }
    return {};
}
