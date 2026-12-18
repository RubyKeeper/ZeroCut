#include "app.h"

#include <gdk/gdkx.h>
#include <stdio.h>
#include <string.h>

static gboolean handle_mpv_events(gpointer data);

static void on_mpv_wakeup(void *ctx) {
    AppState *app = (AppState *)ctx;
    if (g_atomic_int_compare_and_exchange(&app->mpv_wakeup_pending, 0, 1)) {
        g_idle_add(handle_mpv_events, app);
    }
}

void player_init_wakeup(AppState *app) {
    if (app->mpv) {
        g_atomic_int_set(&app->mpv_wakeup_pending, 0);
        mpv_set_wakeup_callback(app->mpv, on_mpv_wakeup, app);
    }
}

/* Безопасное завершение libmpv ДО уничтожения X11-окна (wid) */
void player_shutdown(AppState *app) {
    timeline_cancel_scrub(app);

    if (app->mpv) {
        mpv_set_wakeup_callback(app->mpv, NULL, NULL);
        app->mpv_initialized = FALSE;
        mpv_terminate_destroy(app->mpv);
        app->mpv = NULL;
    }

    while (g_idle_remove_by_data(app)) {
        /* Удаляем все запланированные idle-коллбэки handle_mpv_events */
    }
    g_atomic_int_set(&app->mpv_wakeup_pending, 0);
}

/* Отключение режима проигрывания только сегментов */
void stop_play_segments_mode(AppState *app) {
    if (!app->play_segments_only) return;
    app->play_segments_only = FALSE;
    if (app->btn_play_segs) {
        g_signal_handlers_block_by_func(app->btn_play_segs, G_CALLBACK(on_play_segs_toggled), app);
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(app->btn_play_segs), FALSE);
        g_signal_handlers_unblock_by_func(app->btn_play_segs, G_CALLBACK(on_play_segs_toggled), app);
    }
}

void seek_to_time(AppState *app, double target, gboolean exact) {
    if (!app->current_file || !app->mpv || !app->mpv_initialized || app->duration <= 0.0) return;
    if (target < 0.0) target = 0.0;
    if (target > app->duration) target = app->duration;

    app->kf_seek_dir = 0;
    app->current_pos = target;
    char buf[32];
    format_time(target, buf, sizeof(buf));
    gtk_label_set_text(GTK_LABEL(app->lbl_cur), buf);
    redraw_timeline(app);

    char pos_str[32];
    snprintf(pos_str, sizeof(pos_str), "%.3f", target);
    const char *mode = exact ? "absolute+exact" : "absolute+keyframes";
    const char *cmd[] = {"seek", pos_str, mode, NULL};
    mpv_command_async(app->mpv, 0, cmd);
}

void set_paused_state(AppState *app, gboolean paused) {
    app->is_paused = paused;
    int flag = paused ? 1 : 0;
    if (app->mpv && app->mpv_initialized) {
        mpv_set_property_async(app->mpv, 0, "pause", MPV_FORMAT_FLAG, &flag);
    }
    gtk_button_set_label(GTK_BUTTON(app->btn_play), paused ? "▶ Play" : "⏸ Pause");
    if (paused) {
        stop_play_segments_mode(app);
    }
}

/* Прыжок строго по ключевым кадрам через mpv (с авто-увеличением шага при длинном GOP) */
void seek_keyframe(AppState *app, gboolean forward) {
    if (!app->current_file || !app->mpv || !app->mpv_initialized) return;
    set_paused_state(app, TRUE);

    app->kf_seek_dir = forward ? 1 : -1;
    app->kf_seek_origin = app->current_pos;
    app->kf_seek_step = 0.1;

    const char *offset = forward ? "0.1" : "-0.1";
    const char *cmd[] = {"seek", offset, "relative+keyframes", NULL};
    mpv_command_async(app->mpv, 0, cmd);
}

void step_frame(AppState *app, gboolean forward) {
    if (!app->current_file || !app->mpv || !app->mpv_initialized) return;
    app->kf_seek_dir = 0;
    stop_play_segments_mode(app);
    app->is_paused = TRUE;
    gtk_button_set_label(GTK_BUTTON(app->btn_play), "▶ Play");
    const char *cmd[] = {forward ? "frame-step" : "frame-back-step", NULL};
    mpv_command_async(app->mpv, 0, cmd);
}

void on_prev_kf_clicked(GtkButton *btn G_GNUC_UNUSED, AppState *app) {
    seek_keyframe(app, FALSE);
}

void on_next_kf_clicked(GtkButton *btn G_GNUC_UNUSED, AppState *app) {
    seek_keyframe(app, TRUE);
}

/* Переход к началу или концу активного сегмента */
void on_jump_seg_start(GtkButton *btn G_GNUC_UNUSED, AppState *app) {
    if (app->active_seg_idx >= 0 && app->active_seg_idx < (int)app->segments->len) {
        Segment s = g_array_index(app->segments, Segment, app->active_seg_idx);
        seek_to_time(app, s.start, TRUE);
    }
}

void on_jump_seg_end(GtkButton *btn G_GNUC_UNUSED, AppState *app) {
    if (app->active_seg_idx >= 0 && app->active_seg_idx < (int)app->segments->len) {
        Segment s = g_array_index(app->segments, Segment, app->active_seg_idx);
        seek_to_time(app, s.end, TRUE);
    }
}

/* Управление громкостью */
void apply_volume(AppState *app, double new_vol) {
    if (new_vol < 0.0) new_vol = 0.0;
    if (new_vol > 130.0) new_vol = 130.0;
    app->volume = new_vol;

    if (app->mpv && app->mpv_initialized) {
        mpv_set_property_async(app->mpv, 0, "volume", MPV_FORMAT_DOUBLE, &app->volume);
    }
    if (app->vol_scale) {
        g_signal_handlers_block_by_func(app->vol_scale, G_CALLBACK(on_volume_changed), app);
        gtk_range_set_value(GTK_RANGE(app->vol_scale), app->volume);
        g_signal_handlers_unblock_by_func(app->vol_scale, G_CALLBACK(on_volume_changed), app);
    }
}

void on_volume_changed(GtkRange *range, AppState *app) {
    double val = gtk_range_get_value(range);
    app->volume = val;
    if (app->mpv && app->mpv_initialized) {
        mpv_set_property_async(app->mpv, 0, "volume", MPV_FORMAT_DOUBLE, &app->volume);
    }
}

void toggle_mute(AppState *app) {
    app->is_muted = !app->is_muted;
    int flag = app->is_muted ? 1 : 0;
    if (app->mpv && app->mpv_initialized) {
        mpv_set_property_async(app->mpv, 0, "mute", MPV_FORMAT_FLAG, &flag);
    }
    gtk_button_set_label(GTK_BUTTON(app->btn_mute), app->is_muted ? "🔇" : "🔊");
}

void on_mute_clicked(GtkButton *btn G_GNUC_UNUSED, AppState *app) {
    toggle_mute(app);
}

void toggle_play(AppState *app) {
    if (!app->current_file || !app->mpv_initialized) return;
    app->kf_seek_dir = 0;
    if (app->is_paused) {
        stop_play_segments_mode(app);
        set_paused_state(app, FALSE);
    } else {
        set_paused_state(app, TRUE);
    }
}

void on_play_clicked(GtkButton *btn G_GNUC_UNUSED, AppState *app) {
    toggle_play(app);
}

/* Переключатель режима проигрывания сегментов строго в порядке списка (#1 -> #2 -> ...) */
void on_play_segs_toggled(GtkToggleButton *btn, AppState *app) {
    gboolean active = gtk_toggle_button_get_active(btn);
    if (!active) {
        app->play_segments_only = FALSE;
        set_paused_state(app, TRUE);
        return;
    }

    if (!app->current_file || !app->mpv_initialized || app->segments->len == 0) {
        g_signal_handlers_block_by_func(btn, G_CALLBACK(on_play_segs_toggled), app);
        gtk_toggle_button_set_active(btn, FALSE);
        g_signal_handlers_unblock_by_func(btn, G_CALLBACK(on_play_segs_toggled), app);
        return;
    }

    app->play_segments_only = TRUE;
    app->kf_seek_dir = 0;
    double now = g_get_monotonic_time() / 1e6;

    /* 1. Если ползунок уже внутри активного сегмента — продолжаем с текущей позиции */
    if (app->active_seg_idx >= 0 && app->active_seg_idx < (int)app->segments->len) {
        Segment act = g_array_index(app->segments, Segment, app->active_seg_idx);
        if (app->current_pos >= act.start - 0.001 && app->current_pos < act.end - 0.05) {
            app->skip_cooldown_until = now + 0.15;
            app->is_paused = FALSE;
            int flag = 0;
            mpv_set_property_async(app->mpv, 0, "pause", MPV_FORMAT_FLAG, &flag);
            gtk_button_set_label(GTK_BUTTON(app->btn_play), "⏸ Pause");
            return;
        }
    }

    /* 2. Иначе начинаем с активного сегмента; если дошли до конца последнего — начинаем с #1 */
    int target_idx = 0;
    if (app->active_seg_idx >= 0 && app->active_seg_idx < (int)app->segments->len) {
        Segment act = g_array_index(app->segments, Segment, app->active_seg_idx);
        gboolean at_end_of_last = (app->active_seg_idx == (int)app->segments->len - 1) &&
                                  (app->current_pos >= act.end - 0.05);
        target_idx = at_end_of_last ? 0 : app->active_seg_idx;
    }

    Segment target_seg = g_array_index(app->segments, Segment, target_idx);
    select_segment_by_index(app, target_idx);
    app->skip_cooldown_until = now + 0.25;

    app->is_paused = FALSE;
    int flag = 0;
    mpv_set_property_async(app->mpv, 0, "pause", MPV_FORMAT_FLAG, &flag);
    gtk_button_set_label(GTK_BUTTON(app->btn_play), "⏸ Pause");
    seek_to_time(app, target_seg.start, TRUE);
}

/* Клик левой кнопкой по экрану видео -> Play / Pause */
gboolean on_video_press(GtkWidget *w G_GNUC_UNUSED, GdkEventButton *ev, AppState *app) {
    if (ev->button == 1) {
        toggle_play(app);
        return TRUE;
    }
    return FALSE;
}

gboolean on_video_scroll(GtkWidget *w G_GNUC_UNUSED, GdkEventScroll *ev, AppState *app) {
    if (ev->direction == GDK_SCROLL_UP) {
        apply_volume(app, app->volume + 5.0);
        return TRUE;
    } else if (ev->direction == GDK_SCROLL_DOWN) {
        apply_volume(app, app->volume - 5.0);
        return TRUE;
    } else if (ev->direction == GDK_SCROLL_SMOOTH) {
        gdouble dx = 0.0, dy = 0.0;
        if (gdk_event_get_scroll_deltas((GdkEvent *)ev, &dx, &dy)) {
            if (dy < 0.0) {
                apply_volume(app, app->volume + 5.0);
                return TRUE;
            } else if (dy > 0.0) {
                apply_volume(app, app->volume - 5.0);
                return TRUE;
            }
        }
    }
    return FALSE;
}

void load_video(AppState *app, const char *filepath) {
    if (!app->mpv_initialized) {
        g_free(app->pending_file);
        app->pending_file = g_strdup(filepath);
        return;
    }

    char *media_path = resolve_media_path(filepath);
    if (!media_path) {
        char *err = g_strdup_printf("Не удалось найти медиафайл для:\n%s", filepath);
        show_message(GTK_WINDOW(app->window), GTK_MESSAGE_ERROR, "Файл не найден", err);
        g_free(err);
        return;
    }

    timeline_cancel_scrub(app);
    stop_play_segments_mode(app);
    app->kf_seek_dir = 0;
    app->is_loading = TRUE;

    g_free(app->current_file);
    app->current_file = media_path;

    g_array_set_size(app->segments, 0);
    app->active_seg_idx = -1;
    app->next_color_idx = 0;

    load_segments_file(app);
    sync_segment_list(app, FALSE);

    app->is_loading = FALSE;

    app->duration = 0.0;
    app->current_pos = 0.0;
    gtk_label_set_text(GTK_LABEL(app->lbl_cur), "00:00:00.000");
    gtk_label_set_text(GTK_LABEL(app->lbl_dur), "00:00:00.000");
    redraw_timeline(app);

    char *basename = g_path_get_basename(app->current_file);
    char *title = g_strdup_printf("ZeroCut — %s", basename);
    gtk_window_set_title(GTK_WINDOW(app->window), title);
    g_free(title);
    g_free(basename);

    const char *cmd[] = {"loadfile", app->current_file, NULL};
    int rc = mpv_command(app->mpv, cmd);
    if (rc < 0) {
        show_message(GTK_WINDOW(app->window), GTK_MESSAGE_ERROR,
                     "Ошибка загрузки файла", mpv_error_string(rc));
        return;
    }

    int pause = 1;
    mpv_set_property_async(app->mpv, 0, "pause", MPV_FORMAT_FLAG, &pause);
    app->is_paused = TRUE;
    gtk_button_set_label(GTK_BUTTON(app->btn_play), "▶ Play");
}

/* Переход к следующему сегменту строго по порядку в списке */
static void advance_or_stop_segment_playback(AppState *app, double now) {
    int next_idx = app->active_seg_idx + 1;
    if (next_idx >= 0 && next_idx < (int)app->segments->len) {
        Segment next_s = g_array_index(app->segments, Segment, next_idx);
        select_segment_by_index(app, next_idx);
        app->skip_cooldown_until = now + 0.15;
        app->is_paused = FALSE;
        int flag = 0;
        mpv_set_property_async(app->mpv, 0, "pause", MPV_FORMAT_FLAG, &flag);
        gtk_button_set_label(GTK_BUTTON(app->btn_play), "⏸ Pause");
        seek_to_time(app, next_s.start, TRUE);
    } else {
        set_paused_state(app, TRUE);
    }
}

/* Событийная обработка libmpv через wakeup callback (без периодического поллинга) */
static gboolean handle_mpv_events(gpointer data) {
    AppState *app = (AppState *)data;
    g_atomic_int_set(&app->mpv_wakeup_pending, 0);

    while (app->mpv && app->mpv_initialized) {
        mpv_event *ev = mpv_wait_event(app->mpv, 0);
        if (ev->event_id == MPV_EVENT_NONE) break;

        if (ev->event_id == MPV_EVENT_END_FILE) {
            mpv_event_end_file *ef = (mpv_event_end_file *)ev->data;
            if (ef && ef->reason == MPV_END_FILE_REASON_ERROR) {
                show_message(GTK_WINDOW(app->window), GTK_MESSAGE_ERROR,
                             "Ошибка воспроизведения файла",
                             mpv_error_string(ef->error));
            }
        } else if (ev->event_id == MPV_EVENT_PLAYBACK_RESTART) {
            /* Проверка, сдвинулась ли позиция при прыжке по ключевому кадру */
            if (app->kf_seek_dir != 0 && app->duration > 0.0) {
                double pos = app->current_pos;
                if (mpv_get_property(app->mpv, "time-pos", MPV_FORMAT_DOUBLE, &pos) == 0) {
                    gboolean moved = (app->kf_seek_dir > 0)
                        ? (pos > app->kf_seek_origin + 0.01)
                        : (pos < app->kf_seek_origin - 0.01);
                    gboolean can_retry = (app->kf_seek_dir > 0)
                        ? (app->kf_seek_origin + app->kf_seek_step < app->duration)
                        : (app->kf_seek_origin - app->kf_seek_step > 0.0);

                    if (!moved && can_retry && app->kf_seek_step < 10.0) {
                        app->kf_seek_step *= 4.0;
                        double target = CLAMP(app->kf_seek_origin + app->kf_seek_dir * app->kf_seek_step,
                                              0.0, app->duration);
                        char pos_str[32];
                        snprintf(pos_str, sizeof(pos_str), "%.3f", target);
                        const char *cmd[] = {"seek", pos_str, "absolute+keyframes", NULL};
                        mpv_command_async(app->mpv, 0, cmd);
                    } else {
                        app->kf_seek_dir = 0;
                    }
                } else {
                    app->kf_seek_dir = 0;
                }
            }
        } else if (ev->event_id == MPV_EVENT_PROPERTY_CHANGE) {
            mpv_event_property *prop = (mpv_event_property *)ev->data;
            if (!prop || !prop->data) continue;

            if (strcmp(prop->name, "time-pos") == 0 && prop->format == MPV_FORMAT_DOUBLE) {
                if (!app->is_seeking) {
                    app->current_pos = *(double *)prop->data;
                    char buf[32];
                    format_time(app->current_pos, buf, sizeof(buf));
                    gtk_label_set_text(GTK_LABEL(app->lbl_cur), buf);

                    /* Автовыделение сегмента только в обычном режиме */
                    if (!app->play_segments_only) {
                        int hover_idx = find_segment_at_pos(app, app->current_pos);
                        if (hover_idx >= 0) {
                            select_segment_by_index(app, hover_idx);
                        }
                    }

                    /* Логика режима проигрывания отмеченных сегментов по порядку списка */
                    double now = g_get_monotonic_time() / 1e6;
                    if (app->play_segments_only && !app->is_paused && now >= app->skip_cooldown_until) {
                        if (app->segments->len == 0) {
                            set_paused_state(app, TRUE);
                        } else {
                            int idx = app->active_seg_idx;
                            if (idx < 0 || idx >= (int)app->segments->len) idx = 0;
                            Segment s = g_array_index(app->segments, Segment, idx);

                            if (app->current_pos < s.start - 0.05) {
                                app->skip_cooldown_until = now + 0.15;
                                seek_to_time(app, s.start, TRUE);
                            } else if (app->current_pos >= s.end - 0.02) {
                                advance_or_stop_segment_playback(app, now);
                            }
                        }
                    }

                    redraw_timeline(app);
                }
            } else if (strcmp(prop->name, "duration") == 0 && prop->format == MPV_FORMAT_DOUBLE) {
                app->duration = *(double *)prop->data;
                char buf[32];
                format_time(app->duration, buf, sizeof(buf));
                gtk_label_set_text(GTK_LABEL(app->lbl_dur), buf);

                if (clamp_segments_to_duration(app)) {
                    /* Обновляем UI без лишней перезаписи .zcut при начальной загрузке файла */
                    sync_segment_list(app, FALSE);
                } else {
                    redraw_timeline(app);
                }
            } else if (strcmp(prop->name, "pause") == 0 && prop->format == MPV_FORMAT_FLAG) {
                int paused = *(int *)prop->data;
                app->is_paused = (paused != 0);
                gtk_button_set_label(GTK_BUTTON(app->btn_play), app->is_paused ? "▶ Play" : "⏸ Pause");
                if (app->is_paused && app->play_segments_only) {
                    stop_play_segments_mode(app);
                }
            } else if (strcmp(prop->name, "eof-reached") == 0 && prop->format == MPV_FORMAT_FLAG) {
                int eof = *(int *)prop->data;
                if (eof) {
                    double now = g_get_monotonic_time() / 1e6;
                    if (app->play_segments_only && !app->is_paused) {
                        advance_or_stop_segment_playback(app, now);
                    } else if (!app->is_paused) {
                        set_paused_state(app, TRUE);
                    }
                }
            }
        }
    }
    return G_SOURCE_REMOVE;
}

void on_video_realize(GtkWidget *widget, AppState *app) {
    if (app->mpv_initialized || !app->mpv) return;

    GdkWindow *gdk_win = gtk_widget_get_window(widget);
    if (!gdk_win || !GDK_IS_X11_WINDOW(gdk_win)) {
        show_message(GTK_WINDOW(app->window), GTK_MESSAGE_ERROR,
                     "Неподдерживаемый графический бэкенд",
                     "Для встраивания видео требуется X11 (GDK_BACKEND=x11).");
        return;
    }

    int64_t wid = (int64_t)gdk_x11_window_get_xid(gdk_win);
    mpv_set_option(app->mpv, "wid", MPV_FORMAT_INT64, &wid);
    int rc = mpv_initialize(app->mpv);
    if (rc < 0) {
        show_message(GTK_WINDOW(app->window), GTK_MESSAGE_ERROR,
                     "Ошибка инициализации libmpv", mpv_error_string(rc));
        return;
    }

    app->mpv_initialized = TRUE;
    player_init_wakeup(app);

    mpv_set_property_async(app->mpv, 0, "volume", MPV_FORMAT_DOUBLE, &app->volume);
    mpv_observe_property(app->mpv, 0, "time-pos", MPV_FORMAT_DOUBLE);
    mpv_observe_property(app->mpv, 0, "duration", MPV_FORMAT_DOUBLE);
    mpv_observe_property(app->mpv, 0, "pause", MPV_FORMAT_FLAG);
    mpv_observe_property(app->mpv, 0, "eof-reached", MPV_FORMAT_FLAG);

    if (app->pending_file) {
        char *pending = app->pending_file;
        app->pending_file = NULL;
        load_video(app, pending);
        g_free(pending);
    }
}

void on_video_unrealize(GtkWidget *widget G_GNUC_UNUSED, AppState *app) {
    player_shutdown(app);
}
