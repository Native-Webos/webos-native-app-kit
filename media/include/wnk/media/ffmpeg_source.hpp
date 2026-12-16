// SPDX-License-Identifier: GPL-3.0-or-later
//
// MediaSource on the kit's bundled FFmpeg (tools/build-ffmpeg.sh): opens local files (file:// URIs
// or absolute paths) in Matroska/WebM, MP4/MOV, MPEG-TS, raw H.264/HEVC, AAC, MP3, Ogg or WAV and
// delivers the packet contract of wnk/media/media.hpp:
//
//   video  H.264/HEVC as Annex-B access units: MP4/MKV length-prefixed samples go through FFmpeg's
//          h264_mp4toannexb / hevc_mp4toannexb, which also insert the parameter sets before every
//          keyframe; streams that are already Annex-B (MPEG-TS, raw) pass through. VP9/AV1 as is.
//   audio  by audio_path(): passed through when the backend accepts the codec; otherwise, for every
//          codec this FFmpeg build decodes (AAC, AC-3, E-AC-3, MP3/MP2, Opus, Vorbis, FLAC, TrueHD,
//          DTS, PCM), decoded to interleaved S16 stereo for a backend that takes PCM (more channels
//          are downmixed: L = FL + 0.707·C + 0.707·SL, LFE dropped) at the stream's own sample rate,
//          or re-encoded to AC-3 for a backend that takes AC-3 but no PCM (Starfish): mono and
//          stereo stay so, more channels become 5.1, rates other than 32/44.1/48 kHz become 48 kHz,
//          one 1536-sample frame per packet.
//   time   microseconds from the start of the media (the container's start_time is subtracted, so
//          MPEG-TS clips start at 0 like the others).
//
// http:// and https:// URIs are read through the kit's HTTP client (wnk/net/http_stream.hpp: range
// requests, read-ahead, reconnects) behind a custom AVIOContext, so TLS and certificate rules are the
// kit's and the bundled FFmpeg needs no network protocols. That needs FfmpegSourceOptions::http; the
// stream is seekable when the server honours byte ranges.
#pragma once

#include "wnk/media/clearkey.hpp"
#include "wnk/media/media.hpp"
#include "wnk/media/subtitles.hpp"
#include "wnk/net/byte_reader.hpp"
#include "wnk/net/http_stream.hpp"

#include <functional>
#include <memory>
#include <vector>

namespace wnk::media {

struct FfmpegSourceOptions {
    std::shared_ptr<net::HttpTransport> http;  // for http(s) URIs; without it they fail to open
    net::HttpStreamOptions http_stream;
    // Dolby Vision whose base layer is HDR10 (Profile 8.1, 7) is not declared, so it plays as HDR10.
    // Profile 5 is still declared: nothing else shows its colours.
    bool dolby_vision_as_hdr10 = false;
    bool ac3_encode = true;  // offer AudioPath::Ac3 (TrackInfo::ac3_encodable)
    // ClearKey content keys for Common Encryption in MP4 (wnk/media/clearkey.hpp): the demuxer
    // decrypts each sample with them. Encrypted samples without a matching key fail the read.
    ContentKeys decryption_keys;
    // One key for every key ID (32 hex digits): HLS SAMPLE-AES / SAMPLE-AES-CTR in fMP4, whose key
    // comes from EXT-X-KEY's URI rather than by key ID.
    std::string decryption_default_key;
};

class FfmpegSource : public MediaSource {
 public:
    explicit FfmpegSource(FfmpegSourceOptions options = {});
    ~FfmpegSource() override;

    bool open(const std::string &uri, std::string *error) override;
    // Opens a stream read from `reader` (not seekable unless it says so); `name` hints the format
    // by its extension and becomes MediaInfo::uri.
    bool open_reader(std::unique_ptr<net::ByteReader> reader, const std::string &name, std::string *error);
    // The time subtracted from every timestamp, for the next open: the container's start time by
    // default (kNoTime). A stream opened partway through (adaptive streaming after a seek) passes the
    // origin of the first open so its times stay those of the presentation.
    void set_time_origin(int64_t origin_us);
    int64_t time_origin() const;  // in use since the last open
    const MediaInfo &info() const override;
    bool select(int video_track, int audio_track, const BackendCaps &caps, StreamFormat *out,
                std::string *error) override;
    Read read(Packet *out, std::string *error) override;
    bool seek(int64_t pts_us, std::string *error) override;
    void interrupt() override;
    void reset_interrupt() override;
    // Speeds other than 1: the audio is decoded, mixed to stereo PCM and time-stretched (pitch
    // kept), whatever the backend could take as it is; a track that cannot be decoded refuses.
    bool set_speed(double speed, std::string *why) override;

    // "avformat 63.1.100 / avcodec 63.1.100" etc., for logs.
    static std::string version();

    struct Impl;

 private:
    bool open_input(const std::string &name, const std::string &uri, std::string *error);
    std::unique_ptr<Impl> impl_;
};

// Interleaves planar or packed float/S16/S32 samples into S16 stereo, downmixing more channels.
// Exposed for tests. `layout_channels` is the channel count; `order` gives the channel position of
// each input channel using FFmpeg's AV_CHAN_* numbering (FL=0, FR=1, FC=2, LFE=3, BL=4, BR=5,
// SL=9, SR=10), empty for "first two are left/right".
void mix_to_stereo_s16(const float *const *planes, int channels, int samples, const int *order, int16_t *out);

// A subtitle file read whole (SubRip, WebVTT, ASS/SSA, TTML), to show beside media that lacks the track.
struct SubtitleFile {
    TrackInfo info;  // type Subtitle, index = the track asked for
    std::vector<std::shared_ptr<const SubtitleCue>> cues;  // sorted by start, track = info.index
};

// Reads the subtitle file at `uri` (a path, file://, or http(s) through options.http) as track
// `track` (from kExternalSubtitleTrack up, so it never meets a demuxer's stream index). The first
// subtitle stream of the file is used. Blocking: call it on a worker; `cancelled` is polled between
// packets. Names ending .ttml, .dfxp or .xml are TTML, read whole by the kit (wnk/media/ttml.hpp).
bool load_subtitle_file(const std::string &uri, int track, const FfmpegSourceOptions &options, SubtitleFile *out,
                        std::string *error, const std::function<bool()> &cancelled = {});

}  // namespace wnk::media
