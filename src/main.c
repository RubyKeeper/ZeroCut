#include "app.h"

#include <locale.h>
#include <libgen.h>
#include <unistd.h>
#include <stdio.h>
#include <string.h>

static void add_ext_filter(GtkFileFilter *filter, const char *ext) {
    char *lower = g_strdup_printf("*.%s", ext);
    char *upper_ext = g_ascii_strup(ext, -1);
    char *upper = g_strdup_printf("*.%s", upper_ext);
    gtk_file_filter_add_pattern(filter, lower);
    gtk_file_filter_add_pattern(filter, upper);
    g_free(lower);
    g_free(upper_ext);
    g_free(upper);
}

static void on_open_clicked(GtkButton *btn G_GNUC_UNUSED, AppState *app) {
    GtkWidget *dialog = gtk_file_chooser_dialog_new(
        "Выберите видео/аудио или файл разметки", GTK_WINDOW(app->window),
        GTK_FILE_CHOOSER_ACTION_OPEN,
        "_Отмена", GTK_RESPONSE_CANCEL,
        "_Открыть", GTK_RESPONSE_ACCEPT, NULL
    );

    static const char *MEDIA_EXTS[] = {
        "wmv", "wma", "asf", "mp4", "m4v", "mkv", "avi", "mov", "webm",
        "flv", "ts", "mts", "m2ts", "mpg", "mpeg",
        "mp3", "m4a", "aac", "flac", "ogg", "opus", "wav", "zcut"
    };
    GtkFileFilter *filter_media = gtk_file_filter_new();
    gtk_file_filter_set_name(filter_media, "Медиафайлы и проекты ZeroCut");
    for (size_t i = 0; i < G_N_ELEMENTS(MEDIA_EXTS); i++) {
        add_ext_filter(filter_media, MEDIA_EXTS[i]);
    }
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(dialog), filter_media);

    GtkFileFilter *filter_zcut = gtk_file_filter_new();
    gtk_file_filter_set_name(filter_zcut, "Проекты сегментов ZeroCut (*.zcut)");
    add_ext_filter(filter_zcut, "zcut");
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(dialog), filter_zcut);

    GtkFileFilter *filter_all = gtk_file_filter_new();
    gtk_file_filter_set_name(filter_all, "Все файлы (*)");
    gtk_file_filter_add_pattern(filter_all, "*");
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(dialog), filter_all);

    if (gtk_dialog_run(GTK_DIALOG(dialog)) == GTK_RESPONSE_ACCEPT) {
        char *filename = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(dialog));
        load_video(app, filename);
        g_free(filename);
    }
    gtk_widget_destroy(dialog);
}

/* Приведение клавиши к латинскому эквиваленту для работы хоткеев в любой раскладке (в т.ч. русской) */
static guint normalize_keyval(GdkEventKey *ev) {
    guint kv = gdk_keyval_to_lower(ev->keyval);
    switch (kv) {
        case GDK_KEY_Cyrillic_sha:      return GDK_KEY_i;
        case GDK_KEY_Cyrillic_shcha:    return GDK_KEY_o;
        case GDK_KEY_Cyrillic_ze:       return GDK_KEY_p;
        case GDK_KEY_Cyrillic_te:       return GDK_KEY_n;
        case GDK_KEY_Cyrillic_softsign: return GDK_KEY_m;
        case GDK_KEY_Cyrillic_ha:       return GDK_KEY_bracketleft;
        case GDK_KEY_Cyrillic_hardsign: return GDK_KEY_bracketright;
        default: break;
    }
    if (kv > 0x007f && kv < 0xff00) {
        GdkKeymap *keymap = gdk_keymap_get_for_display(gdk_display_get_default());
        guint base_kv = 0;
        if (gdk_keymap_translate_keyboard_state(keymap, ev->hardware_keycode, 0, 0,
                                                &base_kv, NULL, NULL, NULL)) {
            return gdk_keyval_to_lower(base_kv);
        }
    }
    return kv;
}

static gboolean on_key_press(GtkWidget *w G_GNUC_UNUSED, GdkEventKey *ev, AppState *app) {
    guint mods = ev->state & gtk_accelerator_get_default_mod_mask();
    gboolean has_ctrl = (mods & GDK_CONTROL_MASK) != 0;
    gboolean has_alt = (mods & GDK_MOD1_MASK) != 0;
    gboolean has_ctrl_or_alt = has_ctrl || has_alt;
    gboolean is_kf_mod = (mods & GDK_SHIFT_MASK) || has_alt;
    GtkWidget *focus = gtk_window_get_focus(GTK_WINDOW(app->window));
    gboolean focus_in_seg_list = (focus == app->seg_view);
    guint keyval = normalize_keyval(ev);

    switch (keyval) {
        case GDK_KEY_space:
            if (has_ctrl_or_alt) return FALSE;
            toggle_play(app);
            return TRUE;
        case GDK_KEY_p:
            if (has_ctrl_or_alt) return FALSE;
            if (app->btn_play_segs) {
                gtk_toggle_button_set_active(
                    GTK_TOGGLE_BUTTON(app->btn_play_segs),
                    !gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(app->btn_play_segs))
                );
            }
            return TRUE;
        case GDK_KEY_i:
            if (has_ctrl_or_alt) return FALSE;
            on_set_in(NULL, app);
            return TRUE;
        case GDK_KEY_o:
            if (has_ctrl_or_alt) return FALSE;
            on_set_out(NULL, app);
            return TRUE;
        case GDK_KEY_n:
            if (has_ctrl_or_alt) return FALSE;
            on_new_segment(NULL, app);
            return TRUE;
        case GDK_KEY_bracketleft:
            if (has_ctrl_or_alt) return FALSE;
            on_jump_seg_start(NULL, app);
            return TRUE;
        case GDK_KEY_bracketright:
            if (has_ctrl_or_alt) return FALSE;
            on_jump_seg_end(NULL, app);
            return TRUE;
        case GDK_KEY_m:
            if (has_ctrl_or_alt) return FALSE;
            toggle_mute(app);
            return TRUE;
        case GDK_KEY_Delete:
        case GDK_KEY_KP_Delete:
            if (has_ctrl_or_alt) return FALSE;
            on_del_segment(NULL, app);
            return TRUE;
        case GDK_KEY_Up:
            if (has_alt && !has_ctrl) {
                on_move_segment_up(NULL, app);
                return TRUE;
            }
            if (has_ctrl_or_alt || focus_in_seg_list) return FALSE;
            apply_volume(app, app->volume + 5.0);
            return TRUE;
        case GDK_KEY_Down:
            if (has_alt && !has_ctrl) {
                on_move_segment_down(NULL, app);
                return TRUE;
            }
            if (has_ctrl_or_alt || focus_in_seg_list) return FALSE;
            apply_volume(app, app->volume - 5.0);
            return TRUE;
        case GDK_KEY_Right:
            if (has_ctrl) return FALSE;
            if (!app->current_file || !app->mpv || !app->mpv_initialized) return TRUE;
            if (is_kf_mod) {
                seek_keyframe(app, TRUE);
            } else {
                step_frame(app, TRUE);
            }
            return TRUE;
        case GDK_KEY_Left:
            if (has_ctrl) return FALSE;
            if (!app->current_file || !app->mpv || !app->mpv_initialized) return TRUE;
            if (is_kf_mod) {
                seek_keyframe(app, FALSE);
            } else {
                step_frame(app, FALSE);
            }
            return TRUE;
        default:
            break;
    }
    return FALSE;
}

static gboolean on_window_delete(GtkWidget *w G_GNUC_UNUSED, GdkEvent *ev G_GNUC_UNUSED, AppState *app) {
    if (app->is_exporting) {
        show_message(GTK_WINDOW(app->window), GTK_MESSAGE_WARNING,
                     "Идёт экспорт",
                     "Дождитесь завершения экспорта перед закрытием приложения.");
        return TRUE;
    }
    /* Завершаем libmpv до разрушения X11-окна */
    player_shutdown(app);
    return FALSE;
}

static void on_drag_data_received(GtkWidget *w G_GNUC_UNUSED, GdkDragContext *ctx,
                                  gint x G_GNUC_UNUSED, gint y G_GNUC_UNUSED,
                                  GtkSelectionData *data, guint info G_GNUC_UNUSED,
                                  guint time, AppState *app) {
    gboolean success = FALSE;
    gchar **uris = gtk_selection_data_get_uris(data);
    if (uris) {
        if (uris[0]) {
            char *path = g_filename_from_uri(uris[0], NULL, NULL);
            if (path) {
                load_video(app, path);
                g_free(path);
                success = TRUE;
            }
        }
        g_strfreev(uris);
    }
    gtk_drag_finish(ctx, success, FALSE, time);
}

static void setup_app_icon(const char *exe_dir) {
    static const int ICON_SIZES[] = {16, 24, 32, 48, 64, 128, 256};
    GList *icons = NULL;

    char *file_path = NULL;
    if (exe_dir && *exe_dir) {
        char *candidate = g_build_filename(exe_dir, "assets", "zerocut.svg", NULL);
        if (g_file_test(candidate, G_FILE_TEST_IS_REGULAR)) {
            file_path = candidate;
        } else {
            g_free(candidate);
        }
    }

    for (size_t i = 0; i < G_N_ELEMENTS(ICON_SIZES); i++) {
        int sz = ICON_SIZES[i];
        GdkPixbuf *pb = NULL;
        if (file_path) {
            pb = gdk_pixbuf_new_from_file_at_scale(file_path, sz, sz, TRUE, NULL);
        }
        if (!pb) {
            pb = gdk_pixbuf_new_from_resource_at_scale("/org/zerocut/zerocut.svg", sz, sz, TRUE, NULL);
        }
        if (pb) {
            icons = g_list_append(icons, pb);
        }
    }

    g_free(file_path);

    if (icons) {
        gtk_window_set_default_icon_list(icons);
        g_list_free_full(icons, g_object_unref);
    }
}

int main(int argc, char *argv[]) {
    /* Встраивание libmpv через wid требует X11-бэкенд (XWayland под Wayland) */
    gdk_set_allowed_backends("x11");
    g_set_prgname("zerocut");
    g_set_application_name("ZeroCut");
    gtk_init(&argc, &argv);
    g_object_set(gtk_settings_get_default(), "gtk-application-prefer-dark-theme", TRUE, NULL);
    setlocale(LC_NUMERIC, "C");

    AppState app = {0};
    app.segments = g_array_new(FALSE, FALSE, sizeof(Segment));
    app.active_seg_idx = -1;
    app.is_paused = TRUE;
    app.volume = 100.0;

    char exe_path[4096] = {0};
    const char *exe_dir = NULL;
    ssize_t len = readlink("/proc/self/exe", exe_path, sizeof(exe_path) - 1);
    if (len != -1) {
        exe_path[len] = '\0';
        exe_dir = dirname(exe_path);
        int written = snprintf(app.cli_path, sizeof(app.cli_path), "%s/bin/zerocut-cli", exe_dir);
        if (written < 0 || (size_t)written >= sizeof(app.cli_path)) {
            app.cli_path[0] = '\0';
        }
    }

    setup_app_icon(exe_dir);

    app.mpv = mpv_create();
    if (!app.mpv) {
        fprintf(stderr, "Не удалось создать контекст libmpv\n");
        g_array_free(app.segments, TRUE);
        return 1;
    }
    mpv_set_option_string(app.mpv, "keep-open", "yes");
    mpv_set_option_string(app.mpv, "input-default-bindings", "no");
    mpv_set_option_string(app.mpv, "input-vo-keyboard", "no");
    mpv_set_option_string(app.mpv, "input-cursor", "no");

    app.window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(app.window), "ZeroCut — Обрезка видео и аудио без потерь");
    gtk_window_set_default_size(GTK_WINDOW(app.window), 1200, 720);
    g_signal_connect(app.window, "delete-event", G_CALLBACK(on_window_delete), &app);
    g_signal_connect(app.window, "destroy", G_CALLBACK(gtk_main_quit), NULL);
    g_signal_connect(app.window, "key-press-event", G_CALLBACK(on_key_press), &app);

    gtk_drag_dest_set(app.window, GTK_DEST_DEFAULT_ALL, NULL, 0, GDK_ACTION_COPY);
    gtk_drag_dest_add_uri_targets(app.window);
    g_signal_connect(app.window, "drag-data-received", G_CALLBACK(on_drag_data_received), &app);

    GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_container_set_border_width(GTK_CONTAINER(vbox), 8);
    gtk_container_add(GTK_CONTAINER(app.window), vbox);

    /* Верхняя панель */
    GtkWidget *top_bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *btn_open = gtk_button_new_with_label("Открыть файл");
    gtk_widget_set_tooltip_text(btn_open, "Открыть медиафайл или проект разметки (.zcut)");
    g_signal_connect(btn_open, "clicked", G_CALLBACK(on_open_clicked), &app);
    gtk_box_pack_start(GTK_BOX(top_bar), btn_open, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(top_bar), gtk_label_new("Клик по видео / Space: Play | P: Сегменты | ←→: кадр | Shift+←→: KF | I / O: границы"), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vbox), top_bar, FALSE, FALSE, 0);

    /* Центр: Видео + Список сегментов */
    GtkWidget *paned = gtk_paned_new(GTK_ORIENTATION_HORIZONTAL);
    app.video_area = gtk_drawing_area_new();
    gtk_widget_set_size_request(app.video_area, 820, 480);
    gtk_widget_add_events(app.video_area, GDK_SCROLL_MASK | GDK_SMOOTH_SCROLL_MASK | GDK_BUTTON_PRESS_MASK);
    g_signal_connect(app.video_area, "scroll-event", G_CALLBACK(on_video_scroll), &app);
    g_signal_connect(app.video_area, "button-press-event", G_CALLBACK(on_video_press), &app);

    GtkCssProvider *css = gtk_css_provider_new();
    gtk_css_provider_load_from_data(css, "drawingarea#video { background-color: #101010; }", -1, NULL);
    gtk_widget_set_name(app.video_area, "video");
    gtk_style_context_add_provider(gtk_widget_get_style_context(app.video_area),
                                   GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(css);

    g_signal_connect(app.video_area, "realize", G_CALLBACK(on_video_realize), &app);
    g_signal_connect(app.video_area, "unrealize", G_CALLBACK(on_video_unrealize), &app);
    gtk_paned_pack1(GTK_PANED(paned), app.video_area, TRUE, FALSE);

    GtkWidget *right_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    app.lbl_seg_header = gtk_label_new("Сегменты для экспорта:");
    gtk_widget_set_halign(app.lbl_seg_header, GTK_ALIGN_START);
    gtk_box_pack_start(GTK_BOX(right_box), app.lbl_seg_header, FALSE, FALSE, 0);

    app.seg_store = gtk_list_store_new(1, G_TYPE_STRING);
    app.seg_view = gtk_tree_view_new_with_model(GTK_TREE_MODEL(app.seg_store));
    g_object_unref(app.seg_store); /* Владение передано GtkTreeView */
    GtkCellRenderer *renderer = gtk_cell_renderer_text_new();
    GtkTreeViewColumn *col = gtk_tree_view_column_new_with_attributes("Отрезки (2x клик — переход)", renderer, "markup", 0, NULL);
    gtk_tree_view_append_column(GTK_TREE_VIEW(app.seg_view), col);

    GtkTreeSelection *sel = gtk_tree_view_get_selection(GTK_TREE_VIEW(app.seg_view));
    g_signal_connect(sel, "changed", G_CALLBACK(on_segment_selection_changed), &app);
    g_signal_connect(app.seg_view, "row-activated", G_CALLBACK(on_segment_row_activated), &app);

    GtkWidget *seg_scroll = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(seg_scroll),
                                   GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(seg_scroll), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(seg_scroll), app.seg_view);
    gtk_box_pack_start(GTK_BOX(right_box), seg_scroll, TRUE, TRUE, 0);

    GtkWidget *seg_btn_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    GtkWidget *btn_new_seg = gtk_button_new_with_label("+ Новый");
    gtk_widget_set_tooltip_text(btn_new_seg, "Создать новый сегмент в текущей позиции (N)");
    g_signal_connect(btn_new_seg, "clicked", G_CALLBACK(on_new_segment), &app);

    app.btn_move_up = gtk_button_new_with_label("↑");
    gtk_widget_set_tooltip_text(app.btn_move_up, "Переместить сегмент выше в списке (Alt + ↑)");
    gtk_widget_set_sensitive(app.btn_move_up, FALSE);
    g_signal_connect(app.btn_move_up, "clicked", G_CALLBACK(on_move_segment_up), &app);

    app.btn_move_down = gtk_button_new_with_label("↓");
    gtk_widget_set_tooltip_text(app.btn_move_down, "Переместить сегмент ниже в списке (Alt + ↓)");
    gtk_widget_set_sensitive(app.btn_move_down, FALSE);
    g_signal_connect(app.btn_move_down, "clicked", G_CALLBACK(on_move_segment_down), &app);

    GtkWidget *btn_del = gtk_button_new_with_label("Удалить");
    gtk_widget_set_tooltip_text(btn_del, "Удалить выбранный сегмент (Delete)");
    g_signal_connect(btn_del, "clicked", G_CALLBACK(on_del_segment), &app);

    gtk_box_pack_start(GTK_BOX(seg_btn_box), btn_new_seg, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(seg_btn_box), app.btn_move_up, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(seg_btn_box), app.btn_move_down, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(seg_btn_box), btn_del, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(right_box), seg_btn_box, FALSE, FALSE, 0);

    gtk_paned_pack2(GTK_PANED(paned), right_box, FALSE, FALSE);
    gtk_box_pack_start(GTK_BOX(vbox), paned, TRUE, TRUE, 0);

    /* Кастомный визуальный таймлайн */
    GtkWidget *time_bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    app.lbl_cur = gtk_label_new("00:00:00.000");

    app.timeline_area = gtk_drawing_area_new();
    gtk_widget_set_size_request(app.timeline_area, -1, 34);
    gtk_widget_add_events(app.timeline_area,
                          GDK_BUTTON_PRESS_MASK | GDK_BUTTON_RELEASE_MASK | GDK_POINTER_MOTION_MASK);
    g_signal_connect(app.timeline_area, "draw", G_CALLBACK(on_timeline_draw), &app);
    g_signal_connect(app.timeline_area, "button-press-event", G_CALLBACK(on_timeline_press), &app);
    g_signal_connect(app.timeline_area, "motion-notify-event", G_CALLBACK(on_timeline_motion), &app);
    g_signal_connect(app.timeline_area, "button-release-event", G_CALLBACK(on_timeline_release), &app);

    app.lbl_dur = gtk_label_new("00:00:00.000");

    gtk_box_pack_start(GTK_BOX(time_bar), app.lbl_cur, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(time_bar), app.timeline_area, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(time_bar), app.lbl_dur, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vbox), time_bar, FALSE, FALSE, 0);

    /* Нижняя панель управления */
    GtkWidget *ctrl_bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);

    GtkWidget *btn_prev_kf = gtk_button_new_with_label("⏮ KF");
    gtk_widget_set_tooltip_text(btn_prev_kf, "Предыдущий ключевой кадр (Shift + ←)");
    g_signal_connect(btn_prev_kf, "clicked", G_CALLBACK(on_prev_kf_clicked), &app);

    app.btn_play = gtk_button_new_with_label("▶ Play");
    gtk_widget_set_tooltip_text(app.btn_play, "Воспроизведение / Пауза (Space или клик по видео)");
    g_signal_connect(app.btn_play, "clicked", G_CALLBACK(on_play_clicked), &app);

    app.btn_play_segs = gtk_toggle_button_new_with_label("▶ Сегменты");
    gtk_widget_set_tooltip_text(app.btn_play_segs, "Проигрывать отмеченные сегменты в порядке списка (P)");
    g_signal_connect(app.btn_play_segs, "toggled", G_CALLBACK(on_play_segs_toggled), &app);

    GtkWidget *btn_next_kf = gtk_button_new_with_label("KF ⏭");
    gtk_widget_set_tooltip_text(btn_next_kf, "Следующий ключевой кадр (Shift + →)");
    g_signal_connect(btn_next_kf, "clicked", G_CALLBACK(on_next_kf_clicked), &app);

    GtkWidget *btn_jump_in = gtk_button_new_with_label("[|◀");
    gtk_widget_set_tooltip_text(btn_jump_in, "Перейти к началу активного сегмента ([)");
    g_signal_connect(btn_jump_in, "clicked", G_CALLBACK(on_jump_seg_start), &app);

    GtkWidget *btn_in = gtk_button_new_with_label("Начало [ I ]");
    gtk_widget_set_tooltip_text(btn_in, "Задать начало сегмента / открыть новый сегмент (I)");
    g_signal_connect(btn_in, "clicked", G_CALLBACK(on_set_in), &app);

    GtkWidget *btn_out = gtk_button_new_with_label("Конец [ O ]");
    gtk_widget_set_tooltip_text(btn_out, "Задать конец сегмента (O)");
    g_signal_connect(btn_out, "clicked", G_CALLBACK(on_set_out), &app);

    GtkWidget *btn_jump_out = gtk_button_new_with_label("▶|]");
    gtk_widget_set_tooltip_text(btn_jump_out, "Перейти к концу активного сегмента (])");
    g_signal_connect(btn_jump_out, "clicked", G_CALLBACK(on_jump_seg_end), &app);

    app.lbl_range = gtk_label_new("Нет активного сегмента");

    /* Блок громкости */
    app.btn_mute = gtk_button_new_with_label("🔊");
    gtk_widget_set_tooltip_text(app.btn_mute, "Выключить / включить звук (M)");
    g_signal_connect(app.btn_mute, "clicked", G_CALLBACK(on_mute_clicked), &app);

    app.vol_scale = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, 0, 130, 5);
    gtk_widget_set_size_request(app.vol_scale, 90, -1);
    gtk_scale_set_draw_value(GTK_SCALE(app.vol_scale), FALSE);
    gtk_range_set_value(GTK_RANGE(app.vol_scale), 100.0);
    gtk_widget_set_tooltip_text(app.vol_scale, "Громкость (↑ / ↓ или колёсико мыши)");
    g_signal_connect(app.vol_scale, "value-changed", G_CALLBACK(on_volume_changed), &app);

    app.btn_exp = gtk_button_new_with_label("Экспорт (Lossless)");
    gtk_widget_set_tooltip_text(app.btn_exp, "Экспортировать сегменты без перекодирования");
    g_signal_connect(app.btn_exp, "clicked", G_CALLBACK(on_export_clicked), &app);

    gtk_box_pack_start(GTK_BOX(ctrl_bar), btn_prev_kf, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(ctrl_bar), app.btn_play, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(ctrl_bar), app.btn_play_segs, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(ctrl_bar), btn_next_kf, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(ctrl_bar), btn_jump_in, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(ctrl_bar), btn_in, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(ctrl_bar), btn_out, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(ctrl_bar), btn_jump_out, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(ctrl_bar), app.lbl_range, FALSE, FALSE, 6);

    gtk_box_pack_end(GTK_BOX(ctrl_bar), app.btn_exp, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(ctrl_bar), app.vol_scale, FALSE, FALSE, 2);
    gtk_box_pack_end(GTK_BOX(ctrl_bar), app.btn_mute, FALSE, FALSE, 0);

    gtk_box_pack_start(GTK_BOX(vbox), ctrl_bar, FALSE, FALSE, 0);

    gtk_widget_show_all(app.window);

    if (argc > 1 && g_file_test(argv[1], G_FILE_TEST_IS_REGULAR)) {
        load_video(&app, argv[1]);
    }

    gtk_main();

    player_shutdown(&app);
    g_array_free(app.segments, TRUE);
    g_free(app.current_file);
    g_free(app.pending_file);
    return 0;
}
