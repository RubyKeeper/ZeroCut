#include <libavformat/avformat.h>
#include <libavutil/timestamp.h>
#include <libavutil/mathematics.h>
#include <sys/stat.h>
#include <unistd.h>
#include <errno.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_TIME_SEC 1e9

typedef struct {
    double start;
    double dur;
    int has_dur;
} CutSegment;

static int parse_double_arg(const char *str, double *out) {
    if (!str || *str == '\0') return 0;
    errno = 0;
    char *end = NULL;
    double val = strtod(str, &end);
    if (errno != 0 || end == str || *end != '\0' || !isfinite(val)) {
        return 0;
    }
    *out = val;
    return 1;
}

static int files_are_same(const char *path_a, const char *path_b) {
    if (!path_a || !path_b) return 0;
    if (strcmp(path_a, path_b) == 0) return 1;
    struct stat st_a, st_b;
    if (stat(path_a, &st_a) == 0 && stat(path_b, &st_b) == 0) {
        return (st_a.st_dev == st_b.st_dev && st_a.st_ino == st_b.st_ino);
    }
    return 0;
}

int main(int argc, char *argv[]) {
    const char *in_file = NULL;
    const char *out_file = NULL;
    CutSegment *segs = NULL;
    int seg_count = 0;
    int seg_cap = 0;

    AVFormatContext *ifmt_ctx = NULL;
    AVFormatContext *ofmt_ctx = NULL;
    int *stream_mapping = NULL;
    int64_t *last_out_dts = NULL;
    int64_t *last_stream_dur_us = NULL;
    int *stream_done = NULL;
    AVPacket *pkt = NULL;
    int opened_out_file = 0;
    int ret = 1;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-i") == 0 && i + 1 < argc) {
            in_file = argv[++i];
        } else if (strcmp(argv[i], "-o") == 0 && i + 1 < argc) {
            out_file = argv[++i];
        } else if (strcmp(argv[i], "-start") == 0 && i + 1 < argc) {
            double st = 0.0;
            if (!parse_double_arg(argv[++i], &st) || st < 0.0 || st > MAX_TIME_SEC) {
                fprintf(stderr, "Некорректное значение -start: %s\n", argv[i]);
                goto cleanup;
            }

            double dur = 0.0;
            int has_dur = 0;
            if (i + 2 < argc && strcmp(argv[i + 1], "-dur") == 0) {
                i++;
                if (!parse_double_arg(argv[++i], &dur) || dur <= 0.0 ||
                    dur > MAX_TIME_SEC || (st + dur) > MAX_TIME_SEC) {
                    fprintf(stderr, "Некорректное значение -dur (должно быть > 0): %s\n", argv[i]);
                    goto cleanup;
                }
                has_dur = 1;
            }

            if (seg_count >= seg_cap) {
                int new_cap = (seg_cap == 0) ? 16 : seg_cap * 2;
                CutSegment *tmp = realloc(segs, (size_t)new_cap * sizeof(CutSegment));
                if (!tmp) {
                    fprintf(stderr, "Недостаточно памяти для списка сегментов\n");
                    goto cleanup;
                }
                segs = tmp;
                seg_cap = new_cap;
            }
            segs[seg_count].start = st;
            segs[seg_count].dur = dur;
            segs[seg_count].has_dur = has_dur;
            seg_count++;
        } else {
            fprintf(stderr, "Неизвестный или неполный аргумент: %s\n", argv[i]);
            goto cleanup;
        }
    }

    if (!in_file || !out_file || seg_count == 0) {
        fprintf(stderr, "Использование: %s -i input.wmv -o output.wmv -start SEC [-dur SEC] [...]\n", argv[0]);
        goto cleanup;
    }

    if (files_are_same(in_file, out_file)) {
        fprintf(stderr, "Ошибка: выходной файл не может совпадать с входным: %s\n", out_file);
        goto cleanup;
    }

    if (avformat_open_input(&ifmt_ctx, in_file, NULL, NULL) < 0) {
        fprintf(stderr, "Не удалось открыть входной файл: %s\n", in_file);
        goto cleanup;
    }
    if (avformat_find_stream_info(ifmt_ctx, NULL) < 0) {
        fprintf(stderr, "Не удалось прочитать потоки файла\n");
        goto cleanup;
    }

    if (avformat_alloc_output_context2(&ofmt_ctx, NULL, NULL, out_file) < 0 || !ofmt_ctx) {
        fprintf(stderr, "Не удалось создать выходной контекст для: %s\n", out_file);
        goto cleanup;
    }

    int nb_streams = (int)ifmt_ctx->nb_streams;
    if (nb_streams <= 0) {
        fprintf(stderr, "Во входном файле отсутствуют потоки\n");
        goto cleanup;
    }

    stream_mapping = av_calloc((size_t)nb_streams, sizeof(int));
    last_out_dts = av_calloc((size_t)nb_streams, sizeof(int64_t));
    last_stream_dur_us = av_calloc((size_t)nb_streams, sizeof(int64_t));
    stream_done = av_calloc((size_t)nb_streams, sizeof(int));
    if (!stream_mapping || !last_out_dts || !last_stream_dur_us || !stream_done) {
        fprintf(stderr, "Ошибка выделения памяти\n");
        goto cleanup;
    }

    int out_stream_idx = 0;
    int video_stream_idx = -1;
    int tracked_av_streams = 0;

    for (int i = 0; i < nb_streams; i++) {
        AVStream *in_stream = ifmt_ctx->streams[i];
        AVCodecParameters *in_par = in_stream->codecpar;
        last_out_dts[i] = AV_NOPTS_VALUE;
        last_stream_dur_us[i] = 0;

        /* Пропускаем встроенные обложки (attached picture), чтобы не ломать поиск ключевых кадров */
        if (in_stream->disposition & AV_DISPOSITION_ATTACHED_PIC) {
            stream_mapping[i] = -1;
            continue;
        }

        if (in_par->codec_type != AVMEDIA_TYPE_AUDIO &&
            in_par->codec_type != AVMEDIA_TYPE_VIDEO &&
            in_par->codec_type != AVMEDIA_TYPE_SUBTITLE) {
            stream_mapping[i] = -1;
            continue;
        }

        if (in_par->codec_type == AVMEDIA_TYPE_VIDEO && video_stream_idx < 0) {
            video_stream_idx = i;
        }
        if (in_par->codec_type == AVMEDIA_TYPE_VIDEO || in_par->codec_type == AVMEDIA_TYPE_AUDIO) {
            tracked_av_streams++;
        }

        stream_mapping[i] = out_stream_idx++;
        AVStream *out_stream = avformat_new_stream(ofmt_ctx, NULL);
        if (!out_stream) {
            fprintf(stderr, "Ошибка создания выходного потока\n");
            goto cleanup;
        }
        if (avcodec_parameters_copy(out_stream->codecpar, in_par) < 0) {
            fprintf(stderr, "Ошибка копирования параметров кодека\n");
            goto cleanup;
        }
        out_stream->codecpar->codec_tag = 0;
        out_stream->time_base = in_stream->time_base;
        out_stream->avg_frame_rate = in_stream->avg_frame_rate;
        out_stream->r_frame_rate = in_stream->r_frame_rate;
        out_stream->disposition = in_stream->disposition;
        out_stream->sample_aspect_ratio = in_stream->sample_aspect_ratio;
        av_dict_copy(&out_stream->metadata, in_stream->metadata, 0);

#if LIBAVFORMAT_VERSION_INT < AV_VERSION_INT(60, 15, 100)
        for (int sd = 0; sd < in_stream->nb_side_data; sd++) {
            const AVPacketSideData *src_sd = &in_stream->side_data[sd];
            uint8_t *dst_data = av_stream_new_side_data(out_stream, src_sd->type, src_sd->size);
            if (dst_data && src_sd->size > 0) {
                memcpy(dst_data, src_sd->data, src_sd->size);
            }
        }
#endif

        if (in_stream->avg_frame_rate.num > 0 && in_stream->avg_frame_rate.den > 0) {
            last_stream_dur_us[i] = av_rescale_q(1, av_inv_q(in_stream->avg_frame_rate), AV_TIME_BASE_Q);
        }
    }

    if (out_stream_idx == 0) {
        fprintf(stderr, "Не найдено поддерживаемых аудио/видео/субтитровых потоков\n");
        goto cleanup;
    }

    av_dict_copy(&ofmt_ctx->metadata, ifmt_ctx->metadata, 0);

    if (!(ofmt_ctx->oformat->flags & AVFMT_NOFILE)) {
        if (avio_open(&ofmt_ctx->pb, out_file, AVIO_FLAG_WRITE) < 0) {
            fprintf(stderr, "Не удалось открыть выходной файл для записи: %s\n", out_file);
            goto cleanup;
        }
        opened_out_file = 1;
    }

    if (avformat_write_header(ofmt_ctx, NULL) < 0) {
        fprintf(stderr, "Ошибка записи заголовка выходного контейнера\n");
        goto cleanup;
    }

    pkt = av_packet_alloc();
    if (!pkt) {
        fprintf(stderr, "Ошибка выделения AVPacket\n");
        goto cleanup;
    }

    /* Учитываем смещение начала контейнера (например, preroll в WMV/ASF или MPEG-TS) */
    int64_t container_start_us = (ifmt_ctx->start_time != AV_NOPTS_VALUE) ? ifmt_ctx->start_time : 0;

    /* Глобальное смещение склейки в микросекундах (AV_TIME_BASE) */
    int64_t global_offset_us = 0;
    int64_t total_packets_written = 0;

    for (int s = 0; s < seg_count; s++) {
        double start_sec = segs[s].start;
        if (ifmt_ctx->duration != AV_NOPTS_VALUE && ifmt_ctx->duration > 0) {
            int64_t file_end_us = container_start_us + ifmt_ctx->duration;
            int64_t req_start_us = container_start_us + (int64_t)llround(start_sec * (double)AV_TIME_BASE);
            if (req_start_us >= file_end_us) {
                fprintf(stderr, "Ошибка: начало сегмента #%d (%.3fс) выходит за пределы длительности файла (%.3fс)\n",
                        s + 1, start_sec, (double)ifmt_ctx->duration / (double)AV_TIME_BASE);
                goto cleanup;
            }
        }
        int64_t seg_start_us = container_start_us + (int64_t)llround(start_sec * (double)AV_TIME_BASE);
        int64_t seg_end_us = segs[s].has_dur
            ? (container_start_us + (int64_t)llround((start_sec + segs[s].dur) * (double)AV_TIME_BASE))
            : INT64_MAX;

        avformat_flush(ifmt_ctx);
        int seek_stream = (video_stream_idx >= 0) ? video_stream_idx : -1;
        int64_t seek_ts = seg_start_us;
        if (seek_stream >= 0) {
            seek_ts = av_rescale_q(seg_start_us, AV_TIME_BASE_Q, ifmt_ctx->streams[seek_stream]->time_base);
        }
        if (av_seek_frame(ifmt_ctx, seek_stream, seek_ts, AVSEEK_FLAG_BACKWARD) < 0) {
            if (seek_stream < 0 || av_seek_frame(ifmt_ctx, -1, seg_start_us, AVSEEK_FLAG_BACKWARD) < 0) {
                fprintf(stderr, "Ошибка: не удалось выполнить seek к %.3fс (сегмент #%d)\n", start_sec, s + 1);
                goto cleanup;
            }
        }

        int got_video_keyframe = (video_stream_idx < 0) ? 1 : 0;
        int64_t seg_base_us = AV_NOPTS_VALUE;
        int64_t seg_max_dur_us = 0;
        int64_t seg_packets_written = 0;
        memset(stream_done, 0, (size_t)nb_streams * sizeof(int));

        while (av_read_frame(ifmt_ctx, pkt) >= 0) {
            int idx = pkt->stream_index;
            if (idx < 0 || idx >= nb_streams || stream_mapping[idx] < 0) {
                av_packet_unref(pkt);
                continue;
            }

            AVStream *in_stream = ifmt_ctx->streams[idx];
            AVStream *out_stream = ofmt_ctx->streams[stream_mapping[idx]];
            int is_main_video = (idx == video_stream_idx);
            int is_av_stream = (in_stream->codecpar->codec_type == AVMEDIA_TYPE_VIDEO ||
                                in_stream->codecpar->codec_type == AVMEDIA_TYPE_AUDIO);

            int64_t raw_dts = (pkt->dts != AV_NOPTS_VALUE) ? pkt->dts : pkt->pts;
            int64_t raw_pts = (pkt->pts != AV_NOPTS_VALUE) ? pkt->pts : raw_dts;
            if (raw_dts == AV_NOPTS_VALUE) {
                av_packet_unref(pkt);
                continue;
            }

            int64_t pkt_dts_us = av_rescale_q(raw_dts, in_stream->time_base, AV_TIME_BASE_Q);
            int64_t pkt_pts_us = av_rescale_q(raw_pts, in_stream->time_base, AV_TIME_BASE_Q);
            int64_t pkt_dur_us = (pkt->duration > 0)
                ? av_rescale_q(pkt->duration, in_stream->time_base, AV_TIME_BASE_Q)
                : 0;
            if (pkt_dur_us > 0) {
                last_stream_dur_us[idx] = pkt_dur_us;
            }

            /* Проверка выхода за правую границу сегмента с учётом B-кадров и A/V-чередования */
            if (segs[s].has_dur && pkt_pts_us > seg_end_us) {
                if (pkt_dts_us > seg_end_us && is_av_stream) {
                    stream_done[idx] = 1;
                }
                av_packet_unref(pkt);

                if (tracked_av_streams > 0) {
                    int done_cnt = 0;
                    for (int k = 0; k < nb_streams; k++) {
                        if (stream_mapping[k] >= 0 && stream_done[k]) {
                            done_cnt++;
                        }
                    }
                    if (done_cnt >= tracked_av_streams) {
                        break;
                    }
                }
                /* Предохранитель: если основной видеопоток уже завершился, не читаем файл далеко вперёд */
                if (video_stream_idx >= 0 && stream_done[video_stream_idx] &&
                    pkt_dts_us > seg_end_us + 2 * AV_TIME_BASE) {
                    break;
                }
                if (video_stream_idx < 0 && pkt_dts_us > seg_end_us + 2 * AV_TIME_BASE) {
                    break;
                }
                continue;
            }

            /* 1. Для видео строго ждём первый ключевой кадр (I-frame) основного видеопотока */
            if (is_main_video && !got_video_keyframe) {
                if (!(pkt->flags & AV_PKT_FLAG_KEY)) {
                    av_packet_unref(pkt);
                    continue;
                }
                got_video_keyframe = 1;
                seg_base_us = pkt_dts_us;
            }

            /* 2. Если видео есть, отбрасываем остальные пакеты, идущие до первого I-frame видео */
            if (!is_main_video && !got_video_keyframe) {
                av_packet_unref(pkt);
                continue;
            }

            /* 3. Для чисто аудиофайлов (без видеопотока) пропускаем пакеты до start_sec */
            if (video_stream_idx < 0 && seg_base_us == AV_NOPTS_VALUE) {
                if (pkt_pts_us < seg_start_us) {
                    av_packet_unref(pkt);
                    continue;
                }
                seg_base_us = pkt_dts_us;
            }

            if (seg_base_us == AV_NOPTS_VALUE) {
                seg_base_us = pkt_dts_us;
            }

            /* Если аудиопакет чуть раньше базового DTS видео после нахождения I-frame */
            if (pkt_dts_us < seg_base_us) {
                av_packet_unref(pkt);
                continue;
            }

            int64_t rel_dts_us = pkt_dts_us - seg_base_us;
            int64_t rel_pts_us = pkt_pts_us - seg_base_us;
            if (rel_dts_us < 0) rel_dts_us = 0;
            if (rel_pts_us < 0) rel_pts_us = 0;

            int64_t est_dur_us = (pkt_dur_us > 0)
                ? pkt_dur_us
                : ((last_stream_dur_us[idx] > 0) ? last_stream_dur_us[idx] : 1000);
            int64_t pkt_end_rel_us = ((rel_pts_us > rel_dts_us) ? rel_pts_us : rel_dts_us) + est_dur_us;
            if (pkt_end_rel_us > seg_max_dur_us) {
                seg_max_dur_us = pkt_end_rel_us;
            }

            int64_t final_dts_us = global_offset_us + rel_dts_us;
            int64_t out_dts = av_rescale_q_rnd(final_dts_us, AV_TIME_BASE_Q, out_stream->time_base,
                                               AV_ROUND_NEAR_INF | AV_ROUND_PASS_MINMAX);
            int64_t pts_dts_diff = (raw_pts > raw_dts)
                ? av_rescale_q_rnd(raw_pts - raw_dts, in_stream->time_base, out_stream->time_base,
                                   AV_ROUND_NEAR_INF | AV_ROUND_PASS_MINMAX)
                : 0;

            pkt->dts = out_dts;
            pkt->pts = out_dts + pts_dts_diff;
            pkt->duration = (pkt->duration > 0)
                ? av_rescale_q(pkt->duration, in_stream->time_base, out_stream->time_base)
                : 0;
            pkt->pos = -1;
            pkt->stream_index = stream_mapping[idx];

            /* Гарантируем строгую монотонность DTS и условие PTS >= DTS */
            if (last_out_dts[idx] != AV_NOPTS_VALUE && pkt->dts <= last_out_dts[idx]) {
                int64_t delta = (last_out_dts[idx] + 1) - pkt->dts;
                pkt->dts += delta;
                pkt->pts += delta;
            }
            if (pkt->pts < pkt->dts) {
                pkt->pts = pkt->dts;
            }
            last_out_dts[idx] = pkt->dts;

            int wret = av_interleaved_write_frame(ofmt_ctx, pkt);
            av_packet_unref(pkt);
            if (wret < 0) {
                char errbuf[AV_ERROR_MAX_STRING_SIZE];
                av_strerror(wret, errbuf, sizeof(errbuf));
                fprintf(stderr, "Ошибка записи пакета: %s\n", errbuf);
                goto cleanup;
            }
            seg_packets_written++;
            total_packets_written++;
        }

        if (seg_packets_written == 0) {
            fprintf(stderr, "Ошибка: сегмент #%d (%.3fс) не содержит данных или ключевых кадров в заданном диапазоне\n",
                    s + 1, start_sec);
            goto cleanup;
        }

        /* Сдвигаем общую временную шкалу для следующего склеиваемого отрезка */
        if (seg_max_dur_us > 0) {
            global_offset_us += seg_max_dur_us;
        }
    }

    if (total_packets_written == 0) {
        fprintf(stderr, "Ошибка: не записано ни одного пакета\n");
        goto cleanup;
    }

    if (av_write_trailer(ofmt_ctx) < 0) {
        fprintf(stderr, "Ошибка записи завершающего заголовка (trailer)\n");
        goto cleanup;
    }

    ret = 0;

cleanup:
    if (pkt) av_packet_free(&pkt);
    av_free(stream_done);
    av_free(last_stream_dur_us);
    av_free(last_out_dts);
    av_free(stream_mapping);
    if (ofmt_ctx) {
        if (!(ofmt_ctx->oformat->flags & AVFMT_NOFILE) && ofmt_ctx->pb) {
            if (avio_closep(&ofmt_ctx->pb) < 0 && ret == 0) {
                fprintf(stderr, "Ошибка закрытия выходного файла\n");
                ret = 1;
            }
        }
        avformat_free_context(ofmt_ctx);
    }
    if (ret != 0 && opened_out_file && out_file) {
        unlink(out_file);
    }
    if (ifmt_ctx) {
        avformat_close_input(&ifmt_ctx);
    }
    free(segs);
    return ret;
}
