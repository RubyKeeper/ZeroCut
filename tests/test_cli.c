#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libavutil/avutil.h>
#include <libavutil/opt.h>
#include <libavutil/display.h>
#include <libavutil/channel_layout.h>
#include <sys/wait.h>
#include <unistd.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ASSERT_TRUE(cond, msg) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL: %s (%s:%d)\n", (msg), __FILE__, __LINE__); \
        return 1; \
    } \
} while (0)

static int run_cli(char *const argv[]) {
    pid_t pid = fork();
    if (pid < 0) return -1;
    if (pid == 0) {
        execv(argv[0], argv);
        _exit(127);
    }
    int status = 0;
    if (waitpid(pid, &status, 0) < 0) return -1;
    if (WIFEXITED(status)) return WEXITSTATUS(status);
    return -1;
}

/* Генерирует синтетический MP4 (6 сек, MPEG-4 с B-кадрами + AAC, метаданные + поворот 90°) */
static int generate_test_mp4(const char *path) {
    AVFormatContext *oc = NULL;
    AVCodecContext *vctx = NULL;
    AVCodecContext *actx = NULL;
    AVFrame *vframe = NULL;
    AVFrame *aframe = NULL;
    AVPacket *pkt = NULL;
    int ret = -1;

    if (avformat_alloc_output_context2(&oc, NULL, "mp4", path) < 0 || !oc) goto fail;
    av_dict_set(&oc->metadata, "title", "ZeroCutTest", 0);

    /* Видеопоток (MPEG-4 с B-кадрами, GOP = 25 кадров = 1 сек) */
    const AVCodec *vcodec = avcodec_find_encoder(AV_CODEC_ID_MPEG4);
    if (!vcodec) goto fail;
    AVStream *vst = avformat_new_stream(oc, NULL);
    if (!vst) goto fail;
    vctx = avcodec_alloc_context3(vcodec);
    if (!vctx) goto fail;

    vctx->width = 160;
    vctx->height = 120;
    vctx->time_base = (AVRational){1, 25};
    vctx->framerate = (AVRational){25, 1};
    vctx->gop_size = 25;
    vctx->max_b_frames = 2;
    vctx->pix_fmt = AV_PIX_FMT_YUV420P;
    vctx->bit_rate = 200000;
    if (oc->oformat->flags & AVFMT_GLOBALHEADER) {
        vctx->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
    }
    if (avcodec_open2(vctx, vcodec, NULL) < 0) goto fail;
    if (avcodec_parameters_from_context(vst->codecpar, vctx) < 0) goto fail;
    vst->time_base = vctx->time_base;
    vst->avg_frame_rate = vctx->framerate;
    av_dict_set(&vst->metadata, "language", "rus", 0);

    /* Матрица поворота 90° */
    int32_t matrix[9];
    av_display_rotation_set(matrix, 90.0);
    AVPacketSideData *sd = av_packet_side_data_new(&vst->codecpar->coded_side_data,
                                                   &vst->codecpar->nb_coded_side_data,
                                                   AV_PKT_DATA_DISPLAYMATRIX,
                                                   sizeof(matrix), 0);
    if (!sd) goto fail;
    memcpy(sd->data, matrix, sizeof(matrix));

    /* Аудиопоток (AAC 48 kHz) */
    const AVCodec *acodec = avcodec_find_encoder(AV_CODEC_ID_AAC);
    if (!acodec) goto fail;
    AVStream *ast = avformat_new_stream(oc, NULL);
    if (!ast) goto fail;
    actx = avcodec_alloc_context3(acodec);
    if (!actx) goto fail;

    actx->sample_rate = 48000;
    av_channel_layout_default(&actx->ch_layout, 1);
    actx->sample_fmt = AV_SAMPLE_FMT_FLTP;
    actx->bit_rate = 64000;
    actx->time_base = (AVRational){1, 48000};
    if (oc->oformat->flags & AVFMT_GLOBALHEADER) {
        actx->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
    }
    if (avcodec_open2(actx, acodec, NULL) < 0) goto fail;
    if (avcodec_parameters_from_context(ast->codecpar, actx) < 0) goto fail;
    ast->time_base = actx->time_base;
    av_dict_set(&ast->metadata, "language", "rus", 0);

    if (avio_open(&oc->pb, path, AVIO_FLAG_WRITE) < 0) goto fail;
    if (avformat_write_header(oc, NULL) < 0) goto fail;

    pkt = av_packet_alloc();
    vframe = av_frame_alloc();
    aframe = av_frame_alloc();
    if (!pkt || !vframe || !aframe) goto fail;

    vframe->format = vctx->pix_fmt;
    vframe->width = vctx->width;
    vframe->height = vctx->height;
    if (av_frame_get_buffer(vframe, 0) < 0) goto fail;

    aframe->format = actx->sample_fmt;
    av_channel_layout_copy(&aframe->ch_layout, &actx->ch_layout);
    aframe->sample_rate = actx->sample_rate;
    aframe->nb_samples = actx->frame_size > 0 ? actx->frame_size : 1024;
    if (av_frame_get_buffer(aframe, 0) < 0) goto fail;

    /* 6 секунд видео (150 кадров) */
    for (int f = 0; f < 150; f++) {
        if (av_frame_make_writable(vframe) < 0) goto fail;
        for (int y = 0; y < vctx->height; y++) {
            memset(vframe->data[0] + y * vframe->linesize[0], (f * 7 + y) & 0xFF, (size_t)vctx->width);
        }
        for (int y = 0; y < vctx->height / 2; y++) {
            memset(vframe->data[1] + y * vframe->linesize[1], 128, (size_t)(vctx->width / 2));
            memset(vframe->data[2] + y * vframe->linesize[2], 128, (size_t)(vctx->width / 2));
        }
        vframe->pts = f;
        if (avcodec_send_frame(vctx, vframe) < 0) goto fail;
        while (avcodec_receive_packet(vctx, pkt) == 0) {
            av_packet_rescale_ts(pkt, vctx->time_base, vst->time_base);
            pkt->stream_index = vst->index;
            if (av_interleaved_write_frame(oc, pkt) < 0) goto fail;
            av_packet_unref(pkt);
        }
    }
    avcodec_send_frame(vctx, NULL);
    while (avcodec_receive_packet(vctx, pkt) == 0) {
        av_packet_rescale_ts(pkt, vctx->time_base, vst->time_base);
        pkt->stream_index = vst->index;
        if (av_interleaved_write_frame(oc, pkt) < 0) goto fail;
        av_packet_unref(pkt);
    }

    /* 6 секунд аудио */
    int64_t total_samples = 6 * 48000;
    for (int64_t s = 0; s < total_samples; s += aframe->nb_samples) {
        if (av_frame_make_writable(aframe) < 0) goto fail;
        float *samples = (float *)aframe->data[0];
        for (int j = 0; j < aframe->nb_samples; j++) {
            samples[j] = 0.25f * sinf(2.0f * 3.14159265f * 440.0f * (float)(s + j) / 48000.0f);
        }
        aframe->pts = s;
        if (avcodec_send_frame(actx, aframe) < 0) goto fail;
        while (avcodec_receive_packet(actx, pkt) == 0) {
            av_packet_rescale_ts(pkt, actx->time_base, ast->time_base);
            pkt->stream_index = ast->index;
            if (av_interleaved_write_frame(oc, pkt) < 0) goto fail;
            av_packet_unref(pkt);
        }
    }
    avcodec_send_frame(actx, NULL);
    while (avcodec_receive_packet(actx, pkt) == 0) {
        av_packet_rescale_ts(pkt, actx->time_base, ast->time_base);
        pkt->stream_index = ast->index;
        if (av_interleaved_write_frame(oc, pkt) < 0) goto fail;
        av_packet_unref(pkt);
    }

    if (av_write_trailer(oc) < 0) goto fail;
    ret = 0;

fail:
    if (pkt) av_packet_free(&pkt);
    if (vframe) av_frame_free(&vframe);
    if (aframe) av_frame_free(&aframe);
    if (vctx) avcodec_free_context(&vctx);
    if (actx) avcodec_free_context(&actx);
    if (oc) {
        if (oc->pb) avio_closep(&oc->pb);
        avformat_free_context(oc);
    }
    return ret;
}

static int verify_output(const char *path, double min_dur_sec, double max_dur_sec, int check_metadata) {
    AVFormatContext *ic = NULL;
    AVPacket *pkt = NULL;
    int64_t *last_dts = NULL;
    int *pkt_counts = NULL;
    int ret = 1;

    ASSERT_TRUE(avformat_open_input(&ic, path, NULL, NULL) == 0, "open output file");
    ASSERT_TRUE(avformat_find_stream_info(ic, NULL) >= 0, "find stream info");
    ASSERT_TRUE(ic->nb_streams == 2, "output must have 2 streams (video + audio)");

    if (check_metadata) {
        AVDictionaryEntry *title = av_dict_get(ic->metadata, "title", NULL, 0);
        ASSERT_TRUE(title && strcmp(title->value, "ZeroCutTest") == 0, "container metadata preserved");

        int found_displaymatrix = 0;
        int found_lang = 0;
        for (unsigned i = 0; i < ic->nb_streams; i++) {
            AVStream *st = ic->streams[i];
            AVDictionaryEntry *lang = av_dict_get(st->metadata, "language", NULL, 0);
            if (lang && strcmp(lang->value, "rus") == 0) found_lang++;
            if (st->codecpar->codec_type == AVMEDIA_TYPE_VIDEO) {
                const AVPacketSideData *sd = av_packet_side_data_get(
                    st->codecpar->coded_side_data,
                    st->codecpar->nb_coded_side_data,
                    AV_PKT_DATA_DISPLAYMATRIX
                );
                if (sd && sd->size >= 9 * sizeof(int32_t)) {
                    double rot = av_display_rotation_get((const int32_t *)sd->data);
                    if (fabs(fabs(rot) - 90.0) < 1.0) found_displaymatrix = 1;
                }
            }
        }
        ASSERT_TRUE(found_lang == 2, "stream language metadata preserved");
        ASSERT_TRUE(found_displaymatrix == 1, "video displaymatrix rotation preserved");
    }

    last_dts = calloc(ic->nb_streams, sizeof(int64_t));
    pkt_counts = calloc(ic->nb_streams, sizeof(int));
    pkt = av_packet_alloc();
    ASSERT_TRUE(last_dts && pkt_counts && pkt, "alloc verifier structs");
    for (unsigned i = 0; i < ic->nb_streams; i++) {
        last_dts[i] = AV_NOPTS_VALUE;
    }

    while (av_read_frame(ic, pkt) >= 0) {
        int idx = pkt->stream_index;
        ASSERT_TRUE(idx >= 0 && (unsigned)idx < ic->nb_streams, "valid stream index");
        ASSERT_TRUE(pkt->dts != AV_NOPTS_VALUE, "packet has valid DTS");
        ASSERT_TRUE(pkt->pts == AV_NOPTS_VALUE || pkt->pts >= pkt->dts, "PTS >= DTS");
        if (last_dts[idx] != AV_NOPTS_VALUE) {
            ASSERT_TRUE(pkt->dts > last_dts[idx], "strictly monotonic DTS");
        }
        last_dts[idx] = pkt->dts;
        pkt_counts[idx]++;
        av_packet_unref(pkt);
    }

    for (unsigned i = 0; i < ic->nb_streams; i++) {
        ASSERT_TRUE(pkt_counts[i] > 10, "each stream has packets");
    }

    double dur = (double)ic->duration / (double)AV_TIME_BASE;
    ASSERT_TRUE(dur >= min_dur_sec && dur <= max_dur_sec, "output duration in expected range");
    ret = 0;

    av_packet_free(&pkt);
    free(last_dts);
    free(pkt_counts);
    avformat_close_input(&ic);
    return ret;
}

int main(void) {
    const char *in_path = "/tmp/zerocut_test_in.mp4";
    const char *out_single = "/tmp/zerocut_test_single.mp4";
    const char *out_concat = "/tmp/zerocut_test_concat.mp4";
    const char *out_empty = "/tmp/zerocut_test_empty.mp4";
    const char *out_bad = "/tmp/zerocut_test_bad.mp4";

    unlink(in_path);
    unlink(out_single);
    unlink(out_concat);
    unlink(out_empty);
    unlink(out_bad);

    printf("[1/5] Генерация синтетического тестового видео (B-кадры + аудио + поворот)...\n");
    ASSERT_TRUE(generate_test_mp4(in_path) == 0, "generate test mp4");

    printf("[2/5] Тест одиночной обрезки + сохранение метаданных и поворота...\n");
    char *argv_single[] = {"bin/zerocut-cli", "-i", (char *)in_path, "-o", (char *)out_single,
                           "-start", "1.0", "-dur", "2.0", NULL};
    ASSERT_TRUE(run_cli(argv_single) == 0, "single cut exit 0");
    ASSERT_TRUE(verify_output(out_single, 1.8, 2.5, 1) == 0, "verify single cut output");

    printf("[3/5] Тест склейки сегментов в нехронологическом порядке списка...\n");
    char *argv_concat[] = {"bin/zerocut-cli", "-i", (char *)in_path, "-o", (char *)out_concat,
                           "-start", "3.0", "-dur", "1.5",
                           "-start", "0.0", "-dur", "1.5", NULL};
    ASSERT_TRUE(run_cli(argv_concat) == 0, "concat exit 0");
    ASSERT_TRUE(verify_output(out_concat, 2.8, 3.6, 1) == 0, "verify concat output");

    printf("[4/5] Тест защиты от перезаписи входного файла...\n");
    char *argv_same[] = {"bin/zerocut-cli", "-i", (char *)in_path, "-o", (char *)in_path,
                         "-start", "0.0", "-dur", "1.0", NULL};
    ASSERT_TRUE(run_cli(argv_same) != 0, "same file must fail");

    printf("[5/5] Тест обработки пустого сегмента, переполнения аргументов и удаления битого файла...\n");
    char *argv_empty[] = {"bin/zerocut-cli", "-i", (char *)in_path, "-o", (char *)out_empty,
                          "-start", "999.0", "-dur", "1.0", NULL};
    ASSERT_TRUE(run_cli(argv_empty) != 0, "empty segment must fail");
    ASSERT_TRUE(access(out_empty, F_OK) != 0, "failed output file must be unlinked");

    char *argv_bad[] = {"bin/zerocut-cli", "-i", (char *)in_path, "-o", (char *)out_bad,
                        "-start", "1e20", "-dur", "1.0", NULL};
    ASSERT_TRUE(run_cli(argv_bad) != 0, "overflow arg must fail");
    ASSERT_TRUE(access(out_bad, F_OK) != 0, "bad arg must not leave file");

    unlink(in_path);
    unlink(out_single);
    unlink(out_concat);
    printf("ALL TESTS PASSED!\n");
    return 0;
}
