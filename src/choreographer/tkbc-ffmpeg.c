// Video capturing via the FFmpeg libraries (libavformat/libavcodec/
// libswscale/libswresample/libavutil) linked directly into this application.
// No separate ffmpeg process is spawned and no pipe is used, so the
// dependency can be linked statically.
//
// Output: MP4 with H.264 video (libopenh264 when available, otherwise any H.264
// or MPEG-4 encoder) in yuv420p at a constant framerate, plus every loaded sound
// track mixed into one AAC stream. Play, pause and seek changes are sampled
// while recording, so the audio follows what was audible during the video.
//
// The captures do not arrive at a constant rate (the render loop only targets
// the framerate, and slow frames, pauses or skipped loop iterations make the
// real capture rate vary). Stamping every capture with the next output slot
// would therefore play the video back faster than it was recorded and make it
// shorter than the recording. Instead every capture is stamped with its
// wall-clock time: captures that arrive late are padded with duplicates of the
// previous frame and captures that arrive early are dropped, so the constant
// framerate file keeps the real-time length and speed.

#include "../global/tkbc-types.h"
#include "raylib.h"

#include <float.h>
#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/audio_fifo.h>
#include <libavutil/channel_layout.h>
#include <libavutil/error.h>
#include <libavutil/imgutils.h>
#include <libavutil/mathematics.h>
#include <libavutil/mem.h>
#include <libavutil/opt.h>
#include <libavutil/samplefmt.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>

#define TKBC_AUDIO_SAMPLE_RATE 48000
#define TKBC_AUDIO_CHANNELS 2
#define TKBC_AUDIO_IO_BUFFER_SIZE 4096
#define TKBC_MUSIC_SEEK_EVENT_EPSILON 0.1
#define TKBC_MUSIC_VOLUME_EVENT_EPSILON 0.001f

/**
 * @brief A byte reader over one track's in-memory encoded audio.
 *
 * Online tracks only exist in memory, so decoding them through a custom
 * AVIOContext keeps the recording path identical for local and network tracks.
 */
typedef struct {
    const unsigned char *data;
    size_t size;
    size_t position;
} Audio_Memory_Reader;

/**
 * @brief One decoder plus resampler and FIFO for a single loaded track.
 *
 * The playback state captured here is what the source sampler saw between two
 * video frames. It is used to turn play/pause/seek changes into a sample
 * accurate event timeline for the recording.
 */
typedef struct {
    UUID id;              // Identity shared with the network protocol.
    char *name;           // Display name, used for log messages.
    unsigned char *data;  // Owned snapshot of the encoded bytes.
    size_t data_size;
    char *file_path;  // Fallback source when no in-memory bytes exist.
    Space space;      // Per-source arena owning name, data and file_path (packed into one
                      // exact-size planet), freed in one call when the source is closed.
    bool valid;       // False when the encoded audio could not be opened.

    // State as sampled from the live music track.
    bool sampled_playing;
    double sampled_position;
    double sampled_time;
    float sampled_volume;
    bool seen;
    bool removed;

    // State used while reconstructing the recording timeline.
    bool play_active;
    double play_position;
    bool play_needs_seek;
    float initial_volume;  // Volume captured when the track was snapshotted.
    float volume;          // Volume applied while mixing at the current sample.

    // Decoder state. The reader is heap allocated because the AVIOContext keeps
    // a pointer to it while the source array may still grow.
    Audio_Memory_Reader *reader;
    AVIOContext *avio;
    AVFormatContext *ic;
    AVCodecContext *dec;
    int stream_idx;
    struct SwrContext *swr;
    AVAudioFifo *fifo;
    bool demux_eof;
    bool drained;
} Audio_Source;

/**
 * @brief A playback change captured while a recording is running.
 */
typedef enum {
    MUSIC_EVENT_PLAY,
    MUSIC_EVENT_PAUSE,
    MUSIC_EVENT_SEEK,
    MUSIC_EVENT_VOLUME,
} Music_Event_Kind;

typedef struct {
    UUID track_id;
    double time;  // Recording time in seconds.
    Music_Event_Kind kind;
    double position;  // Track playback position in seconds.
    float volume;     // Per-track gain for MUSIC_EVENT_VOLUME.
} Music_Event;

struct Process {
    AVFormatContext *oc;
    AVStream *video_st;
    AVCodecContext *video_enc;
    struct SwsContext *sws;
    AVFrame *frame;
    int64_t frame_count;    // Frames sent to the encoder, duplicates included.
    int64_t last_pts;       // pts (in 1/fps units) of the last frame sent, -1 before the first.
    bool has_frame;         // frame holds the last emitted capture and can be re-sent as a duplicate.
    bool timing_started;    // start_time_sec is anchored at the first captured frame.
    double start_time_sec;  // Monotonic timestamp (tkbc_ffmpeg_now_sec()) of the first captured frame.
    int width;              // source width (window)
    int height;             // source height (window)
    int enc_width;          // encoder width (even aligned)
    int enc_height;         // encoder height (even aligned)
    int fps;
    char *output_path;

    // Async video encode: main thread reads back pixels and enqueues the frame;
    // worker does swscale+H.264 encode so recording doesn't stall the render loop.
    pthread_t thread;
    pthread_mutex_t mutex;
    pthread_cond_t cond;
    bool thread_started;
    bool thread_stop;
    bool thread_has_frame;
    bool thread_ok;
    uint8_t *pending_rgba;
    size_t pending_rgba_size;
    int64_t pending_pts;

    // Audio (optional, reconstructed at tkbc_ffmpeg_end()).
    bool has_audio;
    AVStream *audio_st;
    AVCodecContext *audio_enc;
    int64_t audio_next_pts;
    Audio_Source *audio_sources;
    size_t audio_source_count;
    size_t audio_source_capacity;
    Music_Event *music_events;
    size_t music_event_count;
    size_t music_event_capacity;
};

#include "../global/tkbc-utils.h"
#include "tkbc-ffmpeg.h"
#include "tkbc-keymaps.h"

// Higher bitrate => better visual quality (larger files). Raised for scenes
// with rapid screen changes where compression artifacts are more visible.
#define TKBC_VIDEO_BIT_RATE (8000 * 1000)
#define TKBC_AUDIO_BIT_RATE (192 * 1000)
// Longest capture gap, in output frames (about two seconds), that is filled
// with duplicate frames to keep the output constant-framerate. Longer gaps
// (for example the recording was left running while the window was minimized
// or suspended) jump straight to the current timestamp instead of encoding
// thousands of identical frames; the previous frame is held for the gap.
#define TKBC_FFMPEG_MAX_DUPLICATE_FRAMES 120

static void tkbc_ffmpeg_audio_source_close(Audio_Source *src);
static int64_t tkbc_ffmpeg_music_event_sample(const Music_Event *event, int64_t total_samples);

static void tkbc_ffmpeg_free_process(Process *p) {
    if (!p) return;
    if (p->thread_started) {
        pthread_mutex_lock(&p->mutex);
        p->thread_stop = true;
        pthread_cond_broadcast(&p->cond);
        pthread_mutex_unlock(&p->mutex);
        pthread_join(p->thread, NULL);
        pthread_cond_destroy(&p->cond);
        pthread_mutex_destroy(&p->mutex);
    }
    free(p->pending_rgba);
    if (p->frame) av_frame_free(&p->frame);
    if (p->sws) sws_freeContext(p->sws);
    if (p->video_enc) avcodec_free_context(&p->video_enc);
    if (p->audio_enc) avcodec_free_context(&p->audio_enc);
    if (p->audio_sources) {
        for (size_t i = 0; i < p->audio_source_count; ++i) {
            tkbc_ffmpeg_audio_source_close(&p->audio_sources[i]);
        }
        free(p->audio_sources);
    }
    free(p->music_events);
    // NOTE: oc (incl. its streams) is freed by the caller via
    // avformat_free_context() after av_write_trailer()/avio_closep().
    free(p->output_path);
    free(p);
}

static const AVCodec *tkbc_ffmpeg_find_video_encoder(void) {
    // Prefer OpenH264 (BSD-2-Clause, vendored) for H.264 output.
    const AVCodec *c = avcodec_find_encoder_by_name("libopenh264");
    if (c) return c;
    c = avcodec_find_encoder_by_name("libx264");
    if (c) return c;
    c = avcodec_find_encoder(AV_CODEC_ID_H264);
    if (c) return c;
    return avcodec_find_encoder(AV_CODEC_ID_MPEG4);
}

static bool tkbc_ffmpeg_write_packet(AVFormatContext *oc, AVCodecContext *enc, AVStream *st, AVPacket *pkt) {
    av_packet_rescale_ts(pkt, enc->time_base, st->time_base);
    pkt->stream_index = st->index;
    if (av_interleaved_write_frame(oc, pkt) < 0) {
        tkbc_fprintf(stderr, "ERROR", "Could not write frame to output.\n");
        return false;
    }
    return true;
}

static bool tkbc_ffmpeg_drain_video_encoder(Process *p) {
    if (avcodec_send_frame(p->video_enc, NULL) < 0) {
        tkbc_fprintf(stderr, "ERROR", "Could not flush video encoder.\n");
        return false;
    }
    AVPacket *pkt = av_packet_alloc();
    if (!pkt) return false;
    bool ok = true;
    for (;;) {
        int ret = avcodec_receive_packet(p->video_enc, pkt);
        if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF) break;
        if (ret < 0) {
            tkbc_fprintf(stderr, "ERROR", "Error while flushing video encoder.\n");
            ok = false;
            break;
        }
        if (!tkbc_ffmpeg_write_packet(p->oc, p->video_enc, p->video_st, pkt)) {
            ok = false;
            av_packet_unref(pkt);
            break;
        }
        av_packet_unref(pkt);
    }
    av_packet_free(&pkt);
    return ok;
}

// Monotonic wall-clock time in seconds. The recording timestamps must come
// from a real clock, not from the render loop: SetTargetFPS() is only an
// upper limit, so counting loop iterations (frame_count / fps) drifts away
// from real time whenever a frame takes longer than its slot or a loop
// iteration is skipped.
static double tkbc_ffmpeg_now_sec(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        tkbc_fprintf(stderr, "ERROR", "%s\n", strerror(errno));
        exit(0);
    }
    return (double) ts.tv_sec + (double) ts.tv_nsec * 1e-9;
}

// Output slot (pts in 1/fps units) that a capture taken @p elapsed_sec after
// the start of the recording belongs to, rounded to the nearest slot.
static int64_t tkbc_ffmpeg_pts_for_elapsed(double elapsed_sec, int fps) {
    if (elapsed_sec <= 0.0 || fps <= 0) return 0;
    return (int64_t) (elapsed_sec * (double) fps + 0.5);
}

static bool tkbc_ffmpeg_receive_video_packets(Process *p) {
    AVPacket *pkt = av_packet_alloc();
    if (!pkt) return false;
    bool ok = true;
    for (;;) {
        int ret = avcodec_receive_packet(p->video_enc, pkt);
        if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF) break;
        if (ret < 0) {
            tkbc_fprintf(stderr, "ERROR", "Error while encoding video frame.\n");
            ok = false;
            break;
        }
        if (!tkbc_ffmpeg_write_packet(p->oc, p->video_enc, p->video_st, pkt)) {
            ok = false;
            av_packet_unref(pkt);
            break;
        }
        av_packet_unref(pkt);
    }
    av_packet_free(&pkt);
    return ok;
}

// Send the frame currently in p->frame (a fresh capture or, for duplicates,
// the previous capture still held there) to the encoder with the given pts.
static bool tkbc_ffmpeg_submit_frame(Process *p, int64_t pts) {
    p->frame->pts = pts;
    int ret;
    while ((ret = avcodec_send_frame(p->video_enc, p->frame)) == AVERROR(EAGAIN)) {
        if (!tkbc_ffmpeg_receive_video_packets(p)) return false;
    }
    if (ret < 0) {
        tkbc_fprintf(stderr, "ERROR", "Could not send video frame to encoder.\n");
        return false;
    }
    p->frame_count++;
    p->last_pts = pts;
    return tkbc_ffmpeg_receive_video_packets(p);
}

// When captures arrive late, do not re-encode duplicate frames to fill the
// gap: re-encoding the same image is expensive and can create a death spiral
// that slows the whole application (and makes script timing feel sluggish).
// Jump straight to the current wall-clock slot instead; the previous frame is
// conceptually held for the gap and the output keeps real-time duration.
static bool tkbc_ffmpeg_fill_gap(Process *p, int64_t target_pts) {
    (void) p;
    (void) target_pts;
    return true;
}

static void *tkbc_ffmpeg_video_thread(void *arg) {
    Process *p = (Process *) arg;
    for (;;) {
        pthread_mutex_lock(&p->mutex);
        while (!p->thread_stop && !p->thread_has_frame) {
            pthread_cond_wait(&p->cond, &p->mutex);
        }
        if (p->thread_stop && !p->thread_has_frame) {
            pthread_mutex_unlock(&p->mutex);
            break;
        }
        int64_t pts = p->pending_pts;
        // Encode while holding the pending buffer exclusively (main thread only
        // writes when thread_has_frame is false).
        pthread_mutex_unlock(&p->mutex);

        if (av_frame_make_writable(p->frame) < 0) {
            pthread_mutex_lock(&p->mutex);
            p->thread_ok = false;
            p->thread_has_frame = false;
            pthread_cond_broadcast(&p->cond);
            pthread_mutex_unlock(&p->mutex);
            continue;
        }
        const uint8_t *src[4] = {p->pending_rgba, NULL, NULL, NULL};
        int src_ls[4] = {p->width * 4, 0, 0, 0};
        sws_scale(p->sws, src, src_ls, 0, p->height, p->frame->data, p->frame->linesize);
        bool ok = tkbc_ffmpeg_submit_frame(p, pts);

        pthread_mutex_lock(&p->mutex);
        if (ok) {
            p->has_frame = true;
        } else {
            p->thread_ok = false;
        }
        p->thread_has_frame = false;
        pthread_cond_broadcast(&p->cond);
        pthread_mutex_unlock(&p->mutex);
    }
    return NULL;
}

// Recorded duration in seconds. This is derived from the last emitted pts
// (which follows the wall clock), not from the number of captures.
static double tkbc_ffmpeg_duration_sec(const Process *p) {
    if (!p->has_frame || p->fps <= 0) return 0.0;
    return (double) (p->last_pts + 1) / (double) p->fps;
}

// ---------------------------------------------------------------------------
// Audio: every loaded track is decoded from its in-memory encoded bytes (or,
// as a fallback, from its local file path), resampled to the output format and
// mixed into a single AAC stream. Because online tracks exist only in memory,
// using a custom AVIOContext keeps the recording path identical for local and
// network tracks.
//
// Sources are opened and their decoders prepared before the output context
// exists. The output audio stream/encoder is only created once at least one
// source can be decoded, so a failure never leaves a half-added stream behind.
// The actual decode/mix happens in tkbc_ffmpeg_end() where the video duration
// is known and the mix can be truncated to it.
// ---------------------------------------------------------------------------

static int tkbc_ffmpeg_audio_memory_read(void *opaque, uint8_t *buf, int buf_size) {
    Audio_Memory_Reader *r = opaque;
    if (buf_size <= 0 || r->position >= r->size) return AVERROR_EOF;
    size_t remaining = r->size - r->position;
    int n = remaining < (size_t) buf_size ? (int) remaining : buf_size;
    memcpy(buf, r->data + r->position, (size_t) n);
    r->position += (size_t) n;
    return n;
}

static int64_t tkbc_ffmpeg_audio_memory_seek(void *opaque, int64_t offset, int whence) {
    Audio_Memory_Reader *r = opaque;
    int64_t base;
    if (whence == AVSEEK_SIZE) return (int64_t) r->size;
    switch (whence & ~AVSEEK_FORCE) {
    case SEEK_SET: base = 0; break;
    case SEEK_CUR: base = (int64_t) r->position; break;
    case SEEK_END: base = (int64_t) r->size; break;
    default: return AVERROR(EINVAL);
    }
    int64_t target = base + offset;
    if (target < 0) target = 0;
    if (target > (int64_t) r->size) target = (int64_t) r->size;
    r->position = (size_t) target;
    return target;
}

// Release the decoder resources but keep the snapshot metadata. Used when a
// track cannot be opened so the sampler does not retry it on every frame.
static void tkbc_ffmpeg_audio_source_release_decoder(Audio_Source *src) {
    if (!src) return;
    if (src->fifo) av_audio_fifo_free(src->fifo);
    if (src->swr) swr_free(&src->swr);
    if (src->dec) avcodec_free_context(&src->dec);
    if (src->ic) avformat_close_input(&src->ic);
    if (src->avio) {
        av_freep(&src->avio->buffer);
        avio_context_free(&src->avio);
    }
    if (src->reader) av_free(src->reader);
    src->reader = NULL;
    src->stream_idx = -1;
    src->demux_eof = false;
    src->drained = false;
}

static void tkbc_ffmpeg_audio_source_close(Audio_Source *src) {
    if (!src) return;
    // The decoder (and its memory reader over src->data) must be gone before
    // the snapshot bytes in the source space are released.
    tkbc_ffmpeg_audio_source_release_decoder(src);
    space_free_space(&src->space);
    *src = (Audio_Source){0};
}

// Open one source and prepare its decoder, resampler and FIFO. The source owns
// a snapshot of the encoded bytes so later track removal cannot invalidate it.
static bool tkbc_ffmpeg_audio_source_open(Audio_Source *src) {
    src->stream_idx = -1;
    src->demux_eof = false;
    src->drained = false;

    if (src->data && src->data_size > 0) {
        src->reader = av_mallocz(sizeof(*src->reader));
        if (!src->reader) return false;
        src->reader->data = src->data;
        src->reader->size = src->data_size;
        src->reader->position = 0;
        unsigned char *io_buffer = av_malloc(TKBC_AUDIO_IO_BUFFER_SIZE);
        if (!io_buffer) return false;
        src->avio = avio_alloc_context(io_buffer, TKBC_AUDIO_IO_BUFFER_SIZE, 0, src->reader,
                                       tkbc_ffmpeg_audio_memory_read, NULL, tkbc_ffmpeg_audio_memory_seek);
        if (!src->avio) {
            av_free(io_buffer);
            return false;
        }
        src->ic = avformat_alloc_context();
        if (!src->ic) return false;
        src->ic->pb = src->avio;
        // The AVIOContext and its buffer are owned by this source, so prevent
        // libavformat from freeing them when the input is closed.
        src->ic->flags |= AVFMT_FLAG_CUSTOM_IO;
    }

    const char *path = src->ic ? NULL : src->file_path;
    if (!src->ic && !path) return false;
    if (avformat_open_input(&src->ic, path, NULL, NULL) < 0) return false;
    if (avformat_find_stream_info(src->ic, NULL) < 0) return false;

    int idx = av_find_best_stream(src->ic, AVMEDIA_TYPE_AUDIO, -1, -1, NULL, 0);
    if (idx < 0) return false;
    AVStream *in_st = src->ic->streams[idx];
    const AVCodec *dec = avcodec_find_decoder(in_st->codecpar->codec_id);
    if (!dec) return false;

    src->dec = avcodec_alloc_context3(dec);
    if (!src->dec) return false;
    if (avcodec_parameters_to_context(src->dec, in_st->codecpar) < 0 || avcodec_open2(src->dec, dec, NULL) < 0) {
        return false;
    }
    src->stream_idx = idx;

    AVChannelLayout out_layout = AV_CHANNEL_LAYOUT_STEREO;
    if (swr_alloc_set_opts2(&src->swr, &out_layout, AV_SAMPLE_FMT_FLTP, TKBC_AUDIO_SAMPLE_RATE, &src->dec->ch_layout,
                            src->dec->sample_fmt, src->dec->sample_rate, 0, NULL) < 0 ||
        swr_init(src->swr) < 0) {
        return false;
    }

    src->fifo = av_audio_fifo_alloc(AV_SAMPLE_FMT_FLTP, TKBC_AUDIO_CHANNELS, 1024);
    if (!src->fifo) return false;
    return true;
}

// Resample one decoded frame (or flush the resampler with NULL) into the FIFO.
static bool tkbc_ffmpeg_audio_source_fifo_write(Audio_Source *src, AVFrame *frame) {
    int out_capacity = swr_get_out_samples(src->swr, frame ? frame->nb_samples : 0);
    if (out_capacity <= 0) return true;
    uint8_t **out = NULL;
    int linesize = 0;
    if (av_samples_alloc_array_and_samples(&out, &linesize, TKBC_AUDIO_CHANNELS, out_capacity, AV_SAMPLE_FMT_FLTP, 0) <
        0) {
        return false;
    }
    int converted = swr_convert(src->swr, out, out_capacity, frame ? (const uint8_t **) frame->data : NULL,
                                frame ? frame->nb_samples : 0);
    bool ok = true;
    if (converted < 0) {
        ok = false;
    } else if (av_audio_fifo_write(src->fifo, (void **) out, converted) < converted) {
        ok = false;
    }
    if (out) {
        av_freep(&out[0]);
        av_freep(&out);
    }
    return ok;
}

// Seek the source to a track-relative playback position and discard the
// leftover samples of the keyframe the demuxer landed on. If seeking is not
// supported, decoding falls back to the beginning and dropping samples up to
// the requested position.
static bool tkbc_ffmpeg_audio_source_seek_to(Audio_Source *src, double target_sec) {
    if (target_sec < 0.0) target_sec = 0.0;
    bool at_start = target_sec <= 0.0005;
    AVStream *st = src->ic->streams[src->stream_idx];
    double tb = av_q2d(st->time_base);
    double stream_start = st->start_time != AV_NOPTS_VALUE ? (double) st->start_time * tb : 0.0;
    int64_t target_ts = (int64_t) ((target_sec + stream_start) / tb);

    bool seeked = av_seek_frame(src->ic, src->stream_idx, target_ts, AVSEEK_FLAG_BACKWARD) >= 0;
    if (!seeked) {
        // Rewind so the generic drop loop below can reach the target position.
        if (av_seek_frame(src->ic, src->stream_idx, 0, AVSEEK_FLAG_BACKWARD) < 0) {
            tkbc_fprintf(stderr, "WARNING", "Could not seek track %s, muting it for the recording.\n",
                         src->name ? src->name : "(unnamed)");
            return false;
        }
    }
    avcodec_flush_buffers(src->dec);
    swr_close(src->swr);
    if (swr_init(src->swr) < 0) return false;
    av_audio_fifo_reset(src->fifo);
    src->demux_eof = false;
    src->drained = false;
    if (at_start) return true;

    AVPacket *pkt = av_packet_alloc();
    AVFrame *frame = av_frame_alloc();
    if (!pkt || !frame) {
        av_packet_free(&pkt);
        av_frame_free(&frame);
        return false;
    }

    bool ok = true;
    bool reached = false;
    // Used when a stream does not provide timestamps. After a successful seek
    // this assumes the demuxer landed at or before the target, which the skip
    // loop then corrects using the decoded frame durations.
    double auto_sec = seeked ? target_sec : 0.0;

    while (ok && !reached && !src->drained) {
        if (!src->demux_eof) {
            int ret = av_read_frame(src->ic, pkt);
            if (ret < 0) {
                src->demux_eof = true;
                if (avcodec_send_packet(src->dec, NULL) < 0) ok = false;
            } else {
                if (pkt->stream_index == src->stream_idx && avcodec_send_packet(src->dec, pkt) < 0) {
                    ok = false;
                }
                av_packet_unref(pkt);
            }
        }
        if (!ok) break;
        for (;;) {
            int ret = avcodec_receive_frame(src->dec, frame);
            if (ret == AVERROR(EAGAIN)) break;
            if (ret == AVERROR_EOF) {
                src->drained = true;
                break;
            }
            if (ret < 0) {
                ok = false;
                break;
            }
            int64_t fts = frame->best_effort_timestamp;
            if (fts == AV_NOPTS_VALUE) fts = frame->pts;
            double start = fts != AV_NOPTS_VALUE ? (double) fts * tb - stream_start : auto_sec;
            double duration = (double) frame->nb_samples / (double) src->dec->sample_rate;
            double end = start + duration;
            auto_sec = end;
            if (end <= target_sec) {
                av_frame_unref(frame);
                continue;
            }
            if (!tkbc_ffmpeg_audio_source_fifo_write(src, frame)) {
                av_frame_unref(frame);
                ok = false;
                break;
            }
            double drop_sec = target_sec - start;
            if (drop_sec > 0.0) {
                int drop = (int) (drop_sec * (double) TKBC_AUDIO_SAMPLE_RATE + 0.5);
                int available = av_audio_fifo_size(src->fifo);
                if (drop > available) drop = available;
                if (drop > 0) av_audio_fifo_drain(src->fifo, drop);
            }
            reached = true;
            av_frame_unref(frame);
            break;
        }
    }

    if (ok && src->drained && !reached) {
        // The requested position is at or beyond the end of the track. Drop the
        // decoded remainder so this source contributes silence.
        av_audio_fifo_reset(src->fifo);
    }
    av_packet_free(&pkt);
    av_frame_free(&frame);
    return ok;
}

// Decode until the FIFO holds at least @p wanted samples or the source is fully
// drained. Short tracks simply leave fewer samples available; the mixer treats
// the missing samples as silence.
static bool tkbc_ffmpeg_audio_source_pump(Audio_Source *src, int wanted) {
    if (!src->ic || !src->dec) return true;
    AVPacket *pkt = av_packet_alloc();
    AVFrame *frame = av_frame_alloc();
    if (!pkt || !frame) {
        av_packet_free(&pkt);
        av_frame_free(&frame);
        return false;
    }
    bool ok = true;
    while (ok && !src->drained && av_audio_fifo_size(src->fifo) < wanted) {
        if (!src->demux_eof) {
            int ret = av_read_frame(src->ic, pkt);
            if (ret < 0) {
                src->demux_eof = true;
                if (avcodec_send_packet(src->dec, NULL) < 0) ok = false;
            } else {
                if (pkt->stream_index == src->stream_idx && avcodec_send_packet(src->dec, pkt) < 0) {
                    ok = false;
                }
                av_packet_unref(pkt);
            }
        }
        bool received = false;
        if (ok) {
            for (;;) {
                int ret = avcodec_receive_frame(src->dec, frame);
                if (ret == AVERROR(EAGAIN)) break;
                if (ret == AVERROR_EOF) {
                    src->drained = true;
                    break;
                }
                if (ret < 0) {
                    ok = false;
                    break;
                }
                received = true;
                if (!tkbc_ffmpeg_audio_source_fifo_write(src, frame)) {
                    ok = false;
                    break;
                }
                av_frame_unref(frame);
            }
        }
        if (ok && src->drained) {
            if (!tkbc_ffmpeg_audio_source_fifo_write(src, NULL)) ok = false;
            break;
        }
        if (ok && src->demux_eof && !received) {
            // Nothing more will be produced after the flush packet.
            src->drained = true;
            if (!tkbc_ffmpeg_audio_source_fifo_write(src, NULL)) ok = false;
            break;
        }
    }
    av_packet_free(&pkt);
    av_frame_free(&frame);
    return ok;
}

// ---------------------------------------------------------------------------
// Music timeline sampling
// ---------------------------------------------------------------------------

static Audio_Source *tkbc_ffmpeg_audio_source_find(Process *p, UUID track_id) {
    for (size_t i = 0; i < p->audio_source_count; ++i) {
        if (tkbc_uuid_equals(p->audio_sources[i].id, track_id)) return &p->audio_sources[i];
    }
    return NULL;
}

// Snapshot one live track into the recording. The source array may grow later,
// so every address-sensitive allocation inside a source is owned separately.
static Audio_Source *tkbc_ffmpeg_audio_source_add(Process *p, Music_Track *track, double now) {
    if (p->audio_source_count == p->audio_source_capacity) {
        size_t capacity = p->audio_source_capacity ? p->audio_source_capacity * 2 : 8;
        Audio_Source *grown = realloc(p->audio_sources, capacity * sizeof(*grown));
        if (!grown) return NULL;
        p->audio_sources = grown;
        p->audio_source_capacity = capacity;
    }

    Audio_Source *src = &p->audio_sources[p->audio_source_count++];
    *src = (Audio_Source){0};
    src->id = track->id;
    src->stream_idx = -1;
    src->sampled_playing = track->is_playing;
    src->sampled_position = track->position;
    src->sampled_time = now;
    float volume = track->volume;
    if (volume < 0.0f) volume = 0.0f;
    if (volume > 1.0f) volume = 1.0f;
    src->sampled_volume = volume;
    src->initial_volume = volume;
    src->volume = volume;
    // Snapshot name and bytes into the source's own space: one exact-size
    // planet holds everything, so closing the source releases the whole
    // snapshot with a single space_free_space(). The bytes are still copied
    // because the source must survive the track being removed mid-recording.
    bool have_data = track->data && track->data_size > 0;
    size_t name_len = track->file_name ? strlen(track->file_name) + 1 : 0;
    size_t path_len = (!have_data && track->file_path) ? strlen(track->file_path) + 1 : 0;
    size_t planet_size = space_align(8, have_data ? track->data_size : 0) + space_align(8, name_len) + path_len;
    if (planet_size > 0) {
        space_init_capacity(&src->space, planet_size);
    }
    if (track->file_name) src->name = space_strdup(&src->space, track->file_name);
    if (have_data) {
        src->data = (unsigned char *) space_malloc(&src->space, track->data_size);
        if (src->data) {
            memcpy(src->data, track->data, track->data_size);
            src->data_size = track->data_size;
        }
    }
    if (!src->data && track->file_path) {
        src->file_path = space_strdup(&src->space, track->file_path);
    }

    src->valid = (src->data || src->file_path) && tkbc_ffmpeg_audio_source_open(src);
    if (!src->valid) {
        tkbc_fprintf(stderr, "WARNING", "Could not decode track %s, skipping its audio.\n",
                     track->file_name ? track->file_name : "(unnamed)");
        tkbc_ffmpeg_audio_source_release_decoder(src);
    }
    return src;
}

static void tkbc_ffmpeg_append_music_event(Process *p, UUID track_id, Music_Event_Kind kind, double time,
                                           double position, float volume) {
    if (p->music_event_count == p->music_event_capacity) {
        size_t capacity = p->music_event_capacity ? p->music_event_capacity * 2 : 16;
        Music_Event *grown = realloc(p->music_events, capacity * sizeof(*grown));
        if (!grown) return;
        p->music_events = grown;
        p->music_event_capacity = capacity;
    }
    Music_Event *event = &p->music_events[p->music_event_count++];
    event->track_id = track_id;
    event->time = time;
    event->kind = kind;
    event->position = position;
    event->volume = volume;
}

/**
 * @brief Compare the live playback state with the state captured for the last
 * recorded frame and append play/pause/seek events for every change.
 *
 * This is called right before a frame is encoded, so the events use the
 * recording time in seconds (@p now, the wall-clock time since the first
 * captured frame) as their clock. Using the capture count here instead would
 * compress the audio timeline whenever the real framerate dropped below the
 * target. Tracks loaded during the recording are snapshotted when they first
 * appear.
 */
static void tkbc_ffmpeg_sample_music_state(Env *env, double now) {
    if (!env || !env->rendering || !env->ffmpeg) return;
    Process *p = env->ffmpeg;

    for (size_t i = 0; i < p->audio_source_count; ++i) {
        p->audio_sources[i].seen = false;
    }

    for (size_t i = 0; i < env->music_tracks.count; ++i) {
        Music_Track *track = &env->music_tracks.elements[i];
        Audio_Source *src = tkbc_ffmpeg_audio_source_find(p, track->id);
        float volume = tkbc_clamp(track->volume, 0.0f, 1.0f);
        if (!src) {
            src = tkbc_ffmpeg_audio_source_add(p, track, now);
            if (!src) continue;
            src->seen = true;
            if (src->valid && track->is_playing) {
                tkbc_ffmpeg_append_music_event(p, track->id, MUSIC_EVENT_PLAY, now, track->position, 0.0f);
            }
            continue;
        }

        src->seen = true;
        if (src->removed) {
            // The track was removed earlier but is present again (for example
            // after a reconnect resynced the track list). Treat it as a new
            // playback start instead of keeping it muted for the recording.
            src->removed = false;
            src->sampled_playing = false;
            src->sampled_position = track->position;
            src->sampled_time = now;
            if (volume < src->sampled_volume - TKBC_MUSIC_VOLUME_EVENT_EPSILON ||
                volume > src->sampled_volume + TKBC_MUSIC_VOLUME_EVENT_EPSILON) {
                tkbc_ffmpeg_append_music_event(p, track->id, MUSIC_EVENT_VOLUME, now, 0.0, volume);
            }
            src->sampled_volume = volume;
            if (src->valid && track->is_playing) {
                tkbc_ffmpeg_append_music_event(p, track->id, MUSIC_EVENT_PLAY, now, track->position, 0.0f);
                src->sampled_playing = true;
            }
            continue;
        }

        // Volume changes are recorded independently of play/pause so a muted
        // track becomes audible again exactly when the slider was moved.
        if (volume < src->sampled_volume - TKBC_MUSIC_VOLUME_EVENT_EPSILON ||
            volume > src->sampled_volume + TKBC_MUSIC_VOLUME_EVENT_EPSILON) {
            tkbc_ffmpeg_append_music_event(p, track->id, MUSIC_EVENT_VOLUME, now, 0.0, volume);
            src->sampled_volume = volume;
        }

        if (track->is_playing != src->sampled_playing) {
            Music_Event_Kind kind = track->is_playing ? MUSIC_EVENT_PLAY : MUSIC_EVENT_PAUSE;
            tkbc_ffmpeg_append_music_event(p, track->id, kind, now, track->position, 0.0f);
            src->sampled_playing = track->is_playing;
        } else if (track->is_playing) {
            // While playing, the position advances with real time. A larger
            // difference means the user (or a network sync) seeked the track.
            double expected = src->sampled_position + (now - src->sampled_time);
            double delta = (double) track->position - expected;
            if (delta > TKBC_MUSIC_SEEK_EVENT_EPSILON || delta < -TKBC_MUSIC_SEEK_EVENT_EPSILON) {
                tkbc_ffmpeg_append_music_event(p, track->id, MUSIC_EVENT_SEEK, now, track->position, 0.0f);
            }
        }
        src->sampled_position = track->position;
        src->sampled_time = now;
    }

    // A track that disappeared from the live list stops immediately. Keep its
    // snapshot so the already recorded part can still be reconstructed.
    for (size_t i = 0; i < p->audio_source_count; ++i) {
        Audio_Source *src = &p->audio_sources[i];
        if (src->seen || src->removed) continue;
        src->removed = true;
        if (src->sampled_playing && src->valid) {
            double position = src->sampled_position + (now - src->sampled_time);
            tkbc_ffmpeg_append_music_event(p, src->id, MUSIC_EVENT_PAUSE, now, position, 0.0f);
        }
        src->sampled_playing = false;
    }
}

// Create the AAC encoder plus the output stream (no decoding needed here).
static bool tkbc_ffmpeg_setup_audio_encoder(Process *p) {
    const AVCodec *enc = avcodec_find_encoder(AV_CODEC_ID_AAC);
    if (!enc) {
        tkbc_fprintf(stderr, "WARNING", "No AAC encoder available, recording without sound.\n");
        return false;
    }
    p->audio_enc = avcodec_alloc_context3(enc);
    if (!p->audio_enc) {
        return false;
    }
    p->audio_enc->sample_rate = TKBC_AUDIO_SAMPLE_RATE;
    av_channel_layout_default(&p->audio_enc->ch_layout, TKBC_AUDIO_CHANNELS);
    p->audio_enc->sample_fmt = AV_SAMPLE_FMT_FLTP;
    p->audio_enc->bit_rate = TKBC_AUDIO_BIT_RATE;
    p->audio_enc->time_base = (AVRational){1, TKBC_AUDIO_SAMPLE_RATE};
    if (p->oc->oformat->flags & AVFMT_GLOBALHEADER) {
        p->audio_enc->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
    }
    if (avcodec_open2(p->audio_enc, enc, NULL) < 0) {
        tkbc_fprintf(stderr, "WARNING", "Could not open AAC encoder, recording without sound.\n");
        av_channel_layout_uninit(&p->audio_enc->ch_layout);
        avcodec_free_context(&p->audio_enc);
        return false;
    }

    p->audio_st = avformat_new_stream(p->oc, NULL);
    if (!p->audio_st) {
        return false;
    }
    if (avcodec_parameters_from_context(p->audio_st->codecpar, p->audio_enc) < 0) {
        return false;
    }
    p->audio_st->time_base = p->audio_enc->time_base;
    p->audio_st->avg_frame_rate = (AVRational){0, 0};
    p->audio_next_pts = 0;
    return true;
}

static bool tkbc_ffmpeg_encode_audio_frame(Process *p, AVFrame *frame, double max_sec, bool *truncated) {
    if (frame) {
        double t = (double) frame->pts / (double) p->audio_enc->sample_rate;
        if (t >= max_sec) {
            if (truncated) *truncated = true;
            return true;  // drop: beyond video duration
        }
    }
    if (avcodec_send_frame(p->audio_enc, frame) < 0) {
        tkbc_fprintf(stderr, "ERROR", "Could not send audio frame to encoder.\n");
        return false;
    }
    AVPacket *pkt = av_packet_alloc();
    if (!pkt) return false;
    bool ok = true;
    for (;;) {
        int ret = avcodec_receive_packet(p->audio_enc, pkt);
        if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF) break;
        if (ret < 0) {
            tkbc_fprintf(stderr, "ERROR", "Error while encoding audio.\n");
            ok = false;
            break;
        }
        if (!tkbc_ffmpeg_write_packet(p->oc, p->audio_enc, p->audio_st, pkt)) {
            ok = false;
            av_packet_unref(pkt);
            break;
        }
        av_packet_unref(pkt);
    }
    av_packet_free(&pkt);
    return ok;
}

static size_t tkbc_ffmpeg_audio_max_concurrent(Process *p) {
    if (p->audio_source_count == 0 || p->music_event_count == 0) return 0;
    bool *active = calloc(p->audio_source_count, sizeof(*active));
    if (!active) return 0;
    int current = 0;
    int maximum = 0;
    size_t e = 0;
    while (e < p->music_event_count) {
        // Events of one frame share a sample. Apply the whole group before
        // measuring, so swapping tracks (pause A + play B at the same instant)
        // does not look like a temporary overlap and does not halve the gain.
        int64_t sample = tkbc_ffmpeg_music_event_sample(&p->music_events[e], INT64_MAX);
        while (e < p->music_event_count && tkbc_ffmpeg_music_event_sample(&p->music_events[e], INT64_MAX) == sample) {
            Music_Event *event = &p->music_events[e++];
            Audio_Source *src = tkbc_ffmpeg_audio_source_find(p, event->track_id);
            if (!src || !src->valid) continue;
            size_t idx = (size_t) (src - p->audio_sources);
            if (event->kind == MUSIC_EVENT_PLAY) {
                if (!active[idx]) {
                    active[idx] = true;
                    current++;
                }
            } else if (event->kind == MUSIC_EVENT_PAUSE) {
                if (active[idx]) {
                    active[idx] = false;
                    current--;
                }
            }
        }
        if (current < 0) current = 0;
        if (current > maximum) maximum = current;
    }
    free(active);
    return (size_t) maximum;
}

static void tkbc_ffmpeg_apply_music_event(Process *p, Music_Event *event) {
    Audio_Source *src = tkbc_ffmpeg_audio_source_find(p, event->track_id);
    if (!src || !src->valid) return;
    switch (event->kind) {
    case MUSIC_EVENT_PLAY:
        src->play_active = true;
        src->play_position = event->position;
        src->play_needs_seek = true;
        break;
    case MUSIC_EVENT_PAUSE:
        src->play_active = false;
        src->play_position = event->position;
        src->play_needs_seek = false;
        break;
    case MUSIC_EVENT_SEEK:
        src->play_position = event->position;
        if (src->play_active) src->play_needs_seek = true;
        break;
    case MUSIC_EVENT_VOLUME: src->volume = tkbc_clamp(event->volume, 0.0f, 1.0f); break;
    }
}

static int64_t tkbc_ffmpeg_music_event_sample(const Music_Event *event, int64_t total_samples) {
    int64_t sample = (int64_t) (event->time * (double) TKBC_AUDIO_SAMPLE_RATE + 0.5);
    if (sample < 0) sample = 0;
    if (sample > total_samples) sample = total_samples;
    return sample;
}

// Reconstruct the recording audio from the sampled playback events and mix it
// into one AAC stream. Every source is decoded only while it is audible, and
// play/pause/seek events cut or restart it at the recorded frame time.
static bool tkbc_ffmpeg_transcode_audio(Process *p, double max_sec) {
    if (max_sec <= 0 || p->audio_source_count == 0 || !p->audio_enc || !p->audio_st) {
        return true;
    }
    int enc_frame_size = p->audio_enc->frame_size ? p->audio_enc->frame_size : 1024;
    int enc_channels = p->audio_enc->ch_layout.nb_channels;
    int64_t total_samples = (int64_t) (max_sec * (double) TKBC_AUDIO_SAMPLE_RATE + 0.5);
    if (total_samples <= 0) return true;

    for (size_t i = 0; i < p->audio_source_count; ++i) {
        Audio_Source *src = &p->audio_sources[i];
        src->play_active = false;
        src->play_position = 0.0;
        src->play_needs_seek = false;
        src->volume = src->initial_volume;
    }

    // A single fixed gain keeps the level stable when tracks start or stop and
    // prevents clipping when the timeline has overlapping tracks.
    size_t max_concurrent = tkbc_ffmpeg_audio_max_concurrent(p);
    float gain = max_concurrent > 1 ? 1.0f / (float) max_concurrent : 1.0f;

    // Scratch buffer is planar FLTP, matching the encoder sample format.
    uint8_t **scratch = NULL;
    int linesize = 0;
    if (av_samples_alloc_array_and_samples(&scratch, &linesize, enc_channels, enc_frame_size, AV_SAMPLE_FMT_FLTP, 0) <
        0) {
        if (scratch) {
            av_freep(&scratch[0]);
            av_freep(&scratch);
        }
        return false;
    }

    AVFrame *eframe = av_frame_alloc();
    bool ok = eframe != NULL;
    if (ok) {
        eframe->format = p->audio_enc->sample_fmt;
        eframe->sample_rate = p->audio_enc->sample_rate;
        if (av_channel_layout_copy(&eframe->ch_layout, &p->audio_enc->ch_layout) < 0) {
            ok = false;
        }
        eframe->nb_samples = enc_frame_size;
        if (ok && av_frame_get_buffer(eframe, 0) < 0) ok = false;
    }

    size_t event_index = 0;
    int64_t sample_position = 0;
    int frame_fill = 0;
    bool truncated = false;

    // Events at time zero set the initial state before the first sample.
    while (event_index < p->music_event_count &&
           tkbc_ffmpeg_music_event_sample(&p->music_events[event_index], total_samples) <= 0) {
        tkbc_ffmpeg_apply_music_event(p, &p->music_events[event_index++]);
    }

    while (ok && !truncated && sample_position < total_samples) {
        if (frame_fill == 0) {
            if (av_frame_make_writable(eframe) < 0) {
                ok = false;
                break;
            }
            for (int c = 0; c < enc_channels; ++c) {
                memset(eframe->data[c], 0, (size_t) enc_frame_size * sizeof(float));
            }
        }

        int64_t next_event = total_samples;
        if (event_index < p->music_event_count) {
            next_event = tkbc_ffmpeg_music_event_sample(&p->music_events[event_index], total_samples);
        }
        // Apply everything that is due at this exact sample before mixing.
        while (event_index < p->music_event_count &&
               tkbc_ffmpeg_music_event_sample(&p->music_events[event_index], total_samples) <= sample_position) {
            tkbc_ffmpeg_apply_music_event(p, &p->music_events[event_index++]);
        }
        if (event_index < p->music_event_count) {
            next_event = tkbc_ffmpeg_music_event_sample(&p->music_events[event_index], total_samples);
        } else {
            next_event = total_samples;
        }

        int64_t chunk = (int64_t) enc_frame_size - frame_fill;
        if (chunk > total_samples - sample_position) chunk = total_samples - sample_position;
        if (next_event > sample_position && next_event - sample_position < chunk) {
            chunk = next_event - sample_position;
        }
        if (chunk <= 0) break;
        int n = (int) chunk;

        for (size_t i = 0; i < p->audio_source_count; ++i) {
            Audio_Source *src = &p->audio_sources[i];
            if (!src->valid || !src->play_active) continue;

            if (src->play_needs_seek) {
                if (!tkbc_ffmpeg_audio_source_seek_to(src, src->play_position)) {
                    src->play_active = false;
                    src->play_needs_seek = false;
                    continue;
                }
                src->play_needs_seek = false;
            }

            if (!tkbc_ffmpeg_audio_source_pump(src, n)) {
                tkbc_fprintf(stderr, "WARNING", "Could not decode track %s during recording, muting it.\n",
                             src->name ? src->name : "(unnamed)");
                src->play_active = false;
                continue;
            }
            int available = av_audio_fifo_size(src->fifo);
            int take = available < n ? available : n;
            if (take <= 0) continue;
            if (av_audio_fifo_read(src->fifo, (void **) scratch, take) < take) {
                tkbc_fprintf(stderr, "WARNING", "Could not read track %s during recording, muting it.\n",
                             src->name ? src->name : "(unnamed)");
                src->play_active = false;
                continue;
            }
            for (int c = 0; c < enc_channels; ++c) {
                float *dst = (float *) eframe->data[c] + frame_fill;
                const float *part = (const float *) scratch[c];
                float track_gain = gain * src->volume;
                for (int s = 0; s < take; ++s) dst[s] += part[s] * track_gain;
            }
        }

        sample_position += n;
        frame_fill += n;

        if (frame_fill == enc_frame_size) {
            eframe->nb_samples = enc_frame_size;
            eframe->pts = p->audio_next_pts;
            p->audio_next_pts += enc_frame_size;
            if (!tkbc_ffmpeg_encode_audio_frame(p, eframe, max_sec, &truncated)) ok = false;
            frame_fill = 0;
        }
    }

    if (ok && !truncated && frame_fill > 0) {
        eframe->nb_samples = frame_fill;
        eframe->pts = p->audio_next_pts;
        p->audio_next_pts += frame_fill;
        if (!tkbc_ffmpeg_encode_audio_frame(p, eframe, max_sec, &truncated)) ok = false;
    }

    if (ok) {
        bool dummy = false;
        if (!tkbc_ffmpeg_encode_audio_frame(p, NULL, DBL_MAX, &dummy)) ok = false;
    }

    if (eframe) av_frame_free(&eframe);
    if (scratch) {
        av_freep(&scratch[0]);
        av_freep(&scratch);
    }
    return ok;
}

/**
 * @brief The function captures the current screen into an image and exports
 * it to the given file path.
 *
 * @param path The file path where the screenshot should be saved.
 */
void tkbc_take_screenshot(const char *path) {
    if (IsWindowMinimized() || IsWindowHidden()) {
        tkbc_fprintf(stderr, "WARNING", "SYSTEM: Cannot take screenshot while window is minimized or hidden");
        return;
    }
    Image image = LoadImageFromScreen();
    ExportImage(image, path);  // WARNING: Module required: rtextures
    UnloadImage(image);

    if (FileExists(path))
        tkbc_fprintf(stderr, "WARNING", "SYSTEM: [%s] Screenshot taken successfully\n", path);
    else
        tkbc_fprintf(stderr, "WARNING", "SYSTEM: [%s] Screenshot could not be saved\n", path);
}

/**
 * @brief The function controls the keyboard input of the start and stop video
 * capturing.
 *
 * @param env The global state of the application.
 */
void tkbc_ffmpeg_handler(Env *env) {
    // KEY_B
    if (tkbc_check_keymaps_full(env->keymaps, KMH_TAKE_SCREENSHOT, KEY_MAP_CHECK_KEY_PRESSED)) {

        tkbc_make_dir_recursive_if_not_existis(env->tkbc_dir);
        const char *prefix = space_tprintf("%s%s", env->tkbc_dir, "Choreo Picture - ");
        if (!prefix) {
            goto err_screenshot;
        }

        char *file_name = tkbc_generate_name_with_time_stamp(prefix, ".png");
        space_reset_tspace();
        if (file_name == NULL) {
        err_screenshot:
            tkbc_fprintf(stderr, "ERROR", "No file name for screenshot can be allocated. Screenshot abort.\n");
        } else {

            tkbc_fprintf(stderr, "INFO", "File: %s\n", file_name);
            tkbc_take_screenshot(file_name);
            free(file_name);
        }
    }

    //
    // The handler has to be carefully checked because the same key is used
    // multiple times and that can cause problems, with reinitializing the
    // encoder where the old one is still running.
    //

    // KEY_V && KEY_LEFT_SHIFT && KEY_RIGHT_SHIFT
    if (tkbc_check_keymaps_full(env->keymaps, KMH_END_RECORDING, KEY_MAP_CHECK_KEY_PRESSED_MOD_DOWN)) {
        tkbc_ffmpeg_end(env, false);

    } else if (tkbc_check_keymaps_full(env->keymaps, KMH_BEGIN_RECORDING, KEY_MAP_CHECK_KEY_PRESSED)) {
        if (!env->rendering) {

            tkbc_make_dir_recursive_if_not_existis(env->tkbc_dir);
            const char *prefix = space_tprintf("%s%s", env->tkbc_dir, "Choreo Video - ");
            if (!prefix) {
                goto err_video;
            }
            char *output_file_path = tkbc_generate_name_with_time_stamp(prefix, ".mp4");
            space_reset_tspace();

            tkbc_fprintf(stderr, "INFO", "File: %s\n", output_file_path);
            if (output_file_path == NULL) {
            err_video:
                tkbc_fprintf(stderr, "ERROR", "No file name for screencast can be allocated. Screencast abort.\n");
                return;
            }

            if (!tkbc_ffmpeg_create_proc(env, output_file_path)) {
                env->recording = false;
                env->rendering = false;
            }
            free(output_file_path);
            // This ensures that the frame buffer can be setup and remaining
            // changes can take effect. For example disabling the fps display.
            // Otherwise the fps display would be visible in the final video for
            // just one frame. As a result tkbc_ffmpeg_write_image function is
            // delayed one frame.
            return;
        }
    }

    if (env->rendering) {
        int err = tkbc_ffmpeg_write_image(env);
        if (err == -1) {
            tkbc_ffmpeg_end(env, true);
        }
    }
}

/**
 * @brief Create the in-process video encoder for capturing the current
 * display. Every sound track that is currently playing is snapshotted at its
 * current playback position, decoded from its in-memory encoded bytes (or its
 * local file path as a fallback), mixed together and encoded to AAC, then
 * muxed (truncated to the video duration) when the recording ends. This works
 * for local and network tracks alike.
 *
 * @param env The global state of the application.
 * @param output_file_path The file path of the output video.
 * @return True on success, otherwise false.
 */
bool tkbc_ffmpeg_create_proc(Env *env, const char *output_file_path) {
    if (!env || !output_file_path) return false;
    if (env->rendering && env->ffmpeg) {
        tkbc_fprintf(stderr, "WARNING", "Recording already in progress, ignoring new request.\n");
        return false;
    }
    int width = (int) env->window_width;
    int height = (int) env->window_height;
    int fps = env->fps > 0 ? env->fps : 60;
    if (width <= 0 || height <= 0) {
        tkbc_fprintf(stderr, "ERROR", "Invalid window size %dx%d for recording.\n", width, height);
        return false;
    }

    Process *p = calloc(1, sizeof(*p));
    if (!p) {
        tkbc_fprintf(stderr, "ERROR", "No more memory can be allocated.\n");
        return false;
    }
    p->width = width;
    p->height = height;
    // yuv420p needs even dimensions; scale down by one pixel if odd.
    p->enc_width = width & ~1;
    p->enc_height = height & ~1;
    if (p->enc_width <= 0) p->enc_width = 2;
    if (p->enc_height <= 0) p->enc_height = 2;
    p->fps = fps;
    p->last_pts = -1;
    p->output_path = strdup(output_file_path);
    if (!p->output_path) {
        free(p);
        return false;
    }

    if (avformat_alloc_output_context2(&p->oc, NULL, "mp4", output_file_path) < 0 || !p->oc) {
        tkbc_fprintf(stderr, "ERROR", "Could not allocate mp4 output context.\n");
        tkbc_ffmpeg_free_process(p);
        return false;
    }

    const AVCodec *vcodec = tkbc_ffmpeg_find_video_encoder();
    if (!vcodec) {
        tkbc_fprintf(stderr, "ERROR", "No H.264/MPEG-4 video encoder available in the linked FFmpeg libraries.\n");
        avformat_free_context(p->oc);
        p->oc = NULL;
        tkbc_ffmpeg_free_process(p);
        return false;
    }

    p->video_st = avformat_new_stream(p->oc, NULL);
    if (!p->video_st) {
        tkbc_fprintf(stderr, "ERROR", "Could not allocate video stream.\n");
        avformat_free_context(p->oc);
        p->oc = NULL;
        tkbc_ffmpeg_free_process(p);
        return false;
    }
    p->video_enc = avcodec_alloc_context3(vcodec);
    if (!p->video_enc) {
        tkbc_fprintf(stderr, "ERROR", "Could not allocate video encoder context.\n");
        avformat_free_context(p->oc);
        p->oc = NULL;
        tkbc_ffmpeg_free_process(p);
        return false;
    }
    p->video_enc->width = p->enc_width;
    p->video_enc->height = p->enc_height;
    p->video_enc->pix_fmt = AV_PIX_FMT_YUV420P;
    p->video_enc->time_base = (AVRational){1, fps};
    p->video_enc->framerate = (AVRational){fps, 1};
    p->video_enc->bit_rate = TKBC_VIDEO_BIT_RATE;
    p->video_enc->max_b_frames = 0;
    if (p->oc->oformat->flags & AVFMT_GLOBALHEADER) {
        p->video_enc->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
    }
    if (vcodec->id == AV_CODEC_ID_H264) {
        // Short GOP (0.5s): recovers quickly from compression artifacts on
        // rapid/scene changes while keeping reasonable compression.
        p->video_enc->gop_size = fps > 1 ? fps / 2 : 1;
        p->video_enc->gop_size = 1;
        if (vcodec->name && strcmp(vcodec->name, "libopenh264") == 0) {
            // OpenH264 (BSD-2-Clause): bitrate RC honors target/max bitrate.
            // Allow extra headroom for sudden complex frames (rapid changes).
            av_opt_set(p->video_enc->priv_data, "rc_mode", "bitrate", 0);
            av_opt_set_int(p->video_enc->priv_data, "allow_skip_frames", 0, 0);
            p->video_enc->rc_max_rate = TKBC_VIDEO_BIT_RATE * 2;
            p->video_enc->rc_buffer_size = TKBC_VIDEO_BIT_RATE * 2;
        } else {
            // libx264 / other H.264 encoders.
            av_opt_set(p->video_enc->priv_data, "preset", "medium", 0);
        }
    } else {
        p->video_enc->gop_size = 12;
    }
    if (avcodec_open2(p->video_enc, vcodec, NULL) < 0) {
        tkbc_fprintf(stderr, "ERROR", "Could not open video encoder %s.\n", vcodec->name);
        avformat_free_context(p->oc);
        p->oc = NULL;
        tkbc_ffmpeg_free_process(p);
        return false;
    }
    if (avcodec_parameters_from_context(p->video_st->codecpar, p->video_enc) < 0) {
        tkbc_fprintf(stderr, "ERROR", "Could not copy video params.\n");
        avformat_free_context(p->oc);
        p->oc = NULL;
        tkbc_ffmpeg_free_process(p);
        return false;
    }
    p->video_st->time_base = p->video_enc->time_base;
    p->video_st->avg_frame_rate = (AVRational){fps, 1};
    p->video_st->r_frame_rate = (AVRational){fps, 1};

    // Snapshot every loaded track so it can still start playing later during
    // the recording. Only tracks already playing start with an initial play
    // event. The audio stream is prepared even without any track, so music
    // loaded after the recording began is still captured.
    size_t valid = 0;
    size_t playing = 0;
    for (size_t i = 0; i < env->music_tracks.count; ++i) {
        Music_Track *track = &env->music_tracks.elements[i];
        Audio_Source *src = tkbc_ffmpeg_audio_source_add(p, track, 0.0);
        if (!src || !src->valid) continue;
        valid++;
        if (track->is_playing) {
            tkbc_ffmpeg_append_music_event(p, track->id, MUSIC_EVENT_PLAY, 0.0, track->position, 0.0f);
            playing++;
        }
    }

    if (tkbc_ffmpeg_setup_audio_encoder(p)) {
        p->has_audio = true;
        tkbc_fprintf(stderr, "INFO", "Recording audio for %zu loaded track(s), %zu playing at start.\n", valid,
                     playing);
    } else {
        for (size_t i = 0; i < p->audio_source_count; ++i) {
            tkbc_ffmpeg_audio_source_close(&p->audio_sources[i]);
        }
        free(p->audio_sources);
        p->audio_sources = NULL;
        p->audio_source_count = 0;
        p->audio_source_capacity = 0;
        free(p->music_events);
        p->music_events = NULL;
        p->music_event_count = 0;
        p->music_event_capacity = 0;
        p->has_audio = false;
    }

    p->sws = sws_getContext(width, height, AV_PIX_FMT_RGBA, p->enc_width, p->enc_height, AV_PIX_FMT_YUV420P,
                            SWS_BILINEAR, NULL, NULL, NULL);
    if (!p->sws) {
        tkbc_fprintf(stderr, "ERROR", "Could not create color converter.\n");
        AVFormatContext *oc = p->oc;
        p->oc = NULL;
        avformat_free_context(oc);
        tkbc_ffmpeg_free_process(p);
        return false;
    }
    p->frame = av_frame_alloc();
    if (!p->frame) {
        AVFormatContext *oc = p->oc;
        p->oc = NULL;
        avformat_free_context(oc);
        tkbc_ffmpeg_free_process(p);
        return false;
    }
    p->frame->format = AV_PIX_FMT_YUV420P;
    p->frame->width = p->enc_width;
    p->frame->height = p->enc_height;
    if (av_frame_get_buffer(p->frame, 0) < 0) {
        tkbc_fprintf(stderr, "ERROR", "Could not allocate video frame.\n");
        AVFormatContext *oc = p->oc;
        p->oc = NULL;
        avformat_free_context(oc);
        tkbc_ffmpeg_free_process(p);
        return false;
    }

    p->pending_rgba_size = (size_t) width * (size_t) height * 4;
    p->pending_rgba = (uint8_t *) malloc(p->pending_rgba_size);
    if (!p->pending_rgba) {
        tkbc_fprintf(stderr, "ERROR", "Could not allocate capture buffer.\n");
        AVFormatContext *oc = p->oc;
        p->oc = NULL;
        avformat_free_context(oc);
        tkbc_ffmpeg_free_process(p);
        return false;
    }
    pthread_mutex_init(&p->mutex, NULL);
    pthread_cond_init(&p->cond, NULL);
    p->thread_ok = true;
    if (pthread_create(&p->thread, NULL, tkbc_ffmpeg_video_thread, p) != 0) {
        pthread_cond_destroy(&p->cond);
        pthread_mutex_destroy(&p->mutex);
        tkbc_fprintf(stderr, "ERROR", "Could not start video encoder thread.\n");
        AVFormatContext *oc = p->oc;
        p->oc = NULL;
        avformat_free_context(oc);
        tkbc_ffmpeg_free_process(p);
        return false;
    }
    p->thread_started = true;

    if (!(p->oc->oformat->flags & AVFMT_NOFILE)) {
        if (avio_open(&p->oc->pb, output_file_path, AVIO_FLAG_WRITE) < 0) {
            tkbc_fprintf(stderr, "ERROR", "Could not open output file %s.\n", output_file_path);
            AVFormatContext *oc = p->oc;
            p->oc = NULL;
            avformat_free_context(oc);
            tkbc_ffmpeg_free_process(p);
            return false;
        }
    }
    if (avformat_write_header(p->oc, NULL) < 0) {
        tkbc_fprintf(stderr, "ERROR", "Could not write header to %s.\n", output_file_path);
        if (!(p->oc->oformat->flags & AVFMT_NOFILE)) avio_closep(&p->oc->pb);
        AVFormatContext *oc = p->oc;
        p->oc = NULL;
        avformat_free_context(oc);
        tkbc_ffmpeg_free_process(p);
        return false;
    }

    tkbc_fprintf(stderr, "INFO", "Recording to %s (%dx%d@%d, %s%s)\n", output_file_path, p->enc_width, p->enc_height,
                 fps, vcodec->name, p->has_audio ? " + audio" : "");
    env->ffmpeg = p;
    env->recording = true;
    env->rendering = true;
    return true;
}

/**
 * @brief Finish the recording: flush the encoders, mux pending audio,
 * write the trailer and free the encoder.
 *
 * @param env The global state of the application.
 * @param is_kill_foreced Kept for compatibility; the file is always
 * finalized so it stays playable. True only adds a warning log.
 * @return True on success, otherwise false.
 */
bool tkbc_ffmpeg_end(Env *env, bool is_kill_foreced) {
    if (!env || !env->rendering || !env->ffmpeg) {
        return true;
    }
    if (is_kill_foreced) {
        tkbc_fprintf(stderr, "WARNING", "Recording aborted, finalizing partial file.\n");
    }
    Process *p = env->ffmpeg;
    bool ok = true;

    // Stop encoder thread and wait for any queued frame to finish.
    if (p->thread_started) {
        pthread_mutex_lock(&p->mutex);
        p->thread_stop = true;
        pthread_cond_broadcast(&p->cond);
        while (p->thread_has_frame) {
            pthread_cond_wait(&p->cond, &p->mutex);
        }
        if (!p->thread_ok) ok = false;
        pthread_mutex_unlock(&p->mutex);
        pthread_join(p->thread, NULL);
        p->thread_started = false;
        pthread_cond_destroy(&p->cond);
        pthread_mutex_destroy(&p->mutex);
    }

    // Extend the last frame up to the stop time, following the same
    // wall-clock slots as the captures, so the file length matches how long
    // was recorded even if the last capture was a while ago.
    if (p->timing_started && p->has_frame) {
        double elapsed = tkbc_ffmpeg_now_sec() - p->start_time_sec;
        int64_t target_pts = tkbc_ffmpeg_pts_for_elapsed(elapsed, p->fps);
        if (target_pts > p->last_pts &&
            (!tkbc_ffmpeg_fill_gap(p, target_pts) || !tkbc_ffmpeg_submit_frame(p, target_pts))) {
            ok = false;
        }
    }

    if (!tkbc_ffmpeg_drain_video_encoder(p)) ok = false;

    double duration_sec = tkbc_ffmpeg_duration_sec(p);
    if (p->has_audio && p->music_event_count > 0) {
        double max_sec = duration_sec;
        if (!tkbc_ffmpeg_transcode_audio(p, max_sec)) {
            tkbc_fprintf(stderr, "WARNING", "Audio muxing failed, video is kept.\n");
        }
    }

    if (av_write_trailer(p->oc) < 0) {
        tkbc_fprintf(stderr, "ERROR", "Could not write trailer.\n");
        ok = false;
    }
    if (!(p->oc->oformat->flags & AVFMT_NOFILE)) {
        avio_closep(&p->oc->pb);
    }
    AVFormatContext *oc = p->oc;
    p->oc = NULL;
    avformat_free_context(oc);
    tkbc_fprintf(stderr, "INFO", "Recording finished: %s (%lld frames, %.2f seconds)\n", p->output_path,
                 (long long) p->frame_count, duration_sec);
    tkbc_ffmpeg_free_process(p);
    env->ffmpeg = NULL;
    env->recording = false;
    env->rendering = false;
    return ok;
}

/**
 * @brief Encode one raw RGBA frame.
 *
 * The frame is stamped with its wall-clock output slot (see the file
 * header). Screen readback and music sampling happen on the main thread;
 * expensive swscale+encoding is queued to a worker thread so recording does
 * not stall the render/script loop.
 */
bool tkbc_ffmpeg_write_rgba(Env *env, const unsigned char *rgba, int width, int height) {
    if (!env || !env->rendering || !env->ffmpeg || !rgba) return false;
    Process *p = env->ffmpeg;
    if (width != p->width || height != p->height) {
        tkbc_fprintf(stderr, "ERROR", "Frame size %dx%d does not match recording size %dx%d.\n", width, height,
                     p->width, p->height);
        return false;
    }
    double now = tkbc_ffmpeg_now_sec();
    pthread_mutex_lock(&p->mutex);
    if (!p->thread_ok) {
        pthread_mutex_unlock(&p->mutex);
        return false;
    }
    if (!p->timing_started) {
        p->start_time_sec = now;
        p->timing_started = true;
    }
    double elapsed = now - p->start_time_sec;
    if (elapsed < 0.0) elapsed = 0.0;
    int64_t target_pts = tkbc_ffmpeg_pts_for_elapsed(elapsed, p->fps);
    int64_t last_done = p->last_pts;
    if (p->thread_has_frame && p->pending_pts > last_done) last_done = p->pending_pts;
    if (p->has_frame && target_pts <= last_done) {
        pthread_mutex_unlock(&p->mutex);
        tkbc_ffmpeg_sample_music_state(env, elapsed);
        return true;
    }
    if (p->thread_has_frame) {
        // Encoder is busy: skip this capture instead of blocking the UI.
        pthread_mutex_unlock(&p->mutex);
        tkbc_ffmpeg_sample_music_state(env, elapsed);
        return true;
    }
    pthread_mutex_unlock(&p->mutex);

    // Sample after deciding to enqueue (or we already sampled on drop paths).
    tkbc_ffmpeg_sample_music_state(env, elapsed);

    pthread_mutex_lock(&p->mutex);
    if (!p->thread_ok) {
        pthread_mutex_unlock(&p->mutex);
        return false;
    }
    memcpy(p->pending_rgba, rgba, p->pending_rgba_size);
    p->pending_pts = target_pts;
    p->thread_has_frame = true;
    pthread_cond_signal(&p->cond);
    pthread_mutex_unlock(&p->mutex);
    return true;
}

/**
 * @brief Capture the current window content and encode it.
 *
 * @param env The global state of the application.
 * @return 1 if nothing was encoded, 0 on success, -1 on error.
 */
int tkbc_ffmpeg_write_image(Env *env) {
    if (!env || !env->rendering || !env->ffmpeg) {
        return 1;
    }
    if (IsWindowMinimized() || IsWindowHidden()) {
        return 1;
    }

    Process *p = env->ffmpeg;
    double now = tkbc_ffmpeg_now_sec();
    pthread_mutex_lock(&p->mutex);
    if (!p->thread_ok) {
        pthread_mutex_unlock(&p->mutex);
        return -1;
    }
    double elapsed = (p->timing_started ? (now - p->start_time_sec) : 0.0);
    if (elapsed < 0.0) elapsed = 0.0;
    int64_t target_pts = tkbc_ffmpeg_pts_for_elapsed(elapsed, p->fps);
    int64_t last_done = p->last_pts;
    if (p->thread_has_frame && p->pending_pts > last_done) last_done = p->pending_pts;
    bool busy = p->thread_has_frame;
    bool already_have = p->has_frame && target_pts <= last_done;
    pthread_mutex_unlock(&p->mutex);

    if (busy || already_have) {
        // No need for expensive screen readback when this frame would be dropped.
        tkbc_ffmpeg_sample_music_state(env, p->timing_started ? elapsed : 0.0);
        return 1;
    }

    int ok = 0;
    Image image = LoadImageFromScreen();
    // LoadImageFromScreen() already returns RGBA on desktop; only convert when
    // needed to avoid an extra per-frame conversion/copy.
    if (image.format != PIXELFORMAT_UNCOMPRESSED_R8G8B8A8) {
        ImageFormat(&image, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
    }
    if (image.width != (int) p->width || image.height != (int) p->height) {
        tkbc_fprintf(stderr, "WARNING", "Window size changed during recording (%dx%d), stopping.\n", image.width,
                     image.height);
        UnloadImage(image);
        return -1;
    }
    if (!tkbc_ffmpeg_write_rgba(env, (const unsigned char *) image.data, image.width, image.height)) {
        ok = -1;
    }
    UnloadImage(image);
    return ok;
}
