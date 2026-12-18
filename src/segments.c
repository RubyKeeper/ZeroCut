#include "app.h"

#include <sys/stat.h>
#include <math.h>
#include <unistd.h>
#include <stdio.h>
#include <string.h>

const SegColor SEGMENT_COLORS[] = {
    {0.22, 0.85, 0.42}, /* Изумрудный */
    {0.25, 0.65, 0.96}, /* Голубой */
    {0.96, 0.65, 0.20}, /* Янтарный */
    {0.78, 0.42, 0.94}, /* Фиолетовый */
    {0.94, 0.36, 0.48}, /* Коралловый */
    {0.20, 0.84, 0.80}, /* Бирюзовый */
    {0.90, 0.82, 0.25}, /* Лимонный */
    {0.96, 0.48, 0.72}, /* Розовый */
    {0.48, 0.56, 0.96}, /* Индиго */
    {0.62, 0.88, 0.30}  /* Лаймовый */
};
const int NUM_SEGMENT_COLORS = (int)(sizeof(SEGMENT_COLORS) / sizeof(SEGMENT_COLORS[0]));

void format_time(double sec, char *buf, size_t len) {
    if (!isfinite(sec) || sec < 0.0) sec = 0.0;
    long long total_ms = llround(sec * 1000.0);
    long long hrs = total_ms / 3600000;
    long long mins = (total_ms % 3600000) / 60000;
    long long secs = (total_ms % 60000) / 1000;
    long long ms = total_ms % 1000;
    snprintf(buf, len, "%02lld:%02lld:%02lld.%03lld", hrs, mins, secs, ms);
}

gboolean files_are_same(const char *path_a, const char *path_b) {
    if (!path_a || !path_b) return FALSE;
    if (strcmp(path_a, path_b) == 0) return TRUE;
    struct stat st_a, st_b;
    if (stat(path_a, &st_a) == 0 && stat(path_b, &st_b) == 0) {
        return (st_a.st_dev == st_b.st_dev && st_a.st_ino == st_b.st_ino);
    }
    return FALSE;
}

int safe_color_idx(int idx) {
    int m = idx % NUM_SEGMENT_COLORS;
    return (m < 0) ? (m + NUM_SEGMENT_COLORS) : m;
}

int alloc_next_color(AppState *app) {
    int c = app->next_color_idx;
    app->next_color_idx = (app->next_color_idx + 1) % NUM_SEGMENT_COLORS;
    return c;
}

static void update_move_buttons(AppState *app) {
    gboolean can_up = (app->active_seg_idx > 0 && app->active_seg_idx < (int)app->segments->len);
    gboolean can_down = (app->active_seg_idx >= 0 && app->active_seg_idx + 1 < (int)app->segments->len);
    if (app->btn_move_up) {
        gtk_widget_set_sensitive(app->btn_move_up, can_up);
    }
    if (app->btn_move_down) {
        gtk_widget_set_sensitive(app->btn_move_down, can_down);
    }
}

/* Формирование пути к .zcut рядом с видеофайлом */
static char *get_zcut_path(const char *video_path) {
    if (!video_path) return NULL;
    return g_strdup_printf("%s.zcut", video_path);
}

/* Атомарное автосохранение сегментов в .zcut */
void save_segments_file(AppState *app) {
    if (!app->current_file || app->is_loading) return;

    char *zcut_path = get_zcut_path(app->current_file);
    if (!zcut_path) return;

    if (app->segments->len == 0) {
        if (g_file_test(zcut_path, G_FILE_TEST_IS_REGULAR)) {
            unlink(zcut_path);
        }
        g_free(zcut_path);
        return;
    }

    GString *content = g_string_new(NULL);
    char *base = g_path_get_basename(app->current_file);
    g_string_append(content, "# ZeroCut segments v1\n");
    g_string_append_printf(content, "# file: %s\n", base);
    g_free(base);

    for (guint i = 0; i < app->segments->len; i++) {
        Segment s = g_array_index(app->segments, Segment, i);
        g_string_append_printf(content, "%.6f %.6f %d %d\n",
                               s.start, s.end, s.has_explicit_end ? 1 : 0,
                               safe_color_idx(s.color_idx));
    }

    GError *err = NULL;
    if (!g_file_set_contents(zcut_path, content->str, (gssize)content->len, &err)) {
        g_warning("Не удалось сохранить %s: %s", zcut_path, err ? err->message : "unknown error");
        g_clear_error(&err);
    }

    g_string_free(content, TRUE);
    g_free(zcut_path);
}

/* Загрузка сегментов из .zcut при наличии */
void load_segments_file(AppState *app) {
    if (!app->current_file) return;

    char *zcut_path = get_zcut_path(app->current_file);
    if (!zcut_path || !g_file_test(zcut_path, G_FILE_TEST_IS_REGULAR)) {
        g_free(zcut_path);
        return;
    }

    FILE *f = fopen(zcut_path, "r");
    g_free(zcut_path);
    if (!f) return;

    char line[1024];
    int max_color = -1;
    while (fgets(line, sizeof(line), f)) {
        if (line[0] == '#' || line[0] == '\n' || line[0] == '\r') continue;

        double st = 0.0, en = 0.0;
        int exp_end = 1, col_idx = -1;
        int parsed = sscanf(line, "%lf %lf %d %d", &st, &en, &exp_end, &col_idx);
        if (parsed >= 2) {
            if (!isfinite(st) || !isfinite(en) || st < 0.0 || en < 0.0) continue;
            gboolean has_exp = (parsed >= 3) ? (exp_end != 0) : TRUE;
            if (has_exp && en <= st) continue;
            if (!has_exp && en < st) en = st;

            if (col_idx < 0) {
                col_idx = (int)app->segments->len % NUM_SEGMENT_COLORS;
            }
            Segment s = {
                .start = st,
                .end = en,
                .has_explicit_end = has_exp,
                .color_idx = safe_color_idx(col_idx)
            };
            g_array_append_val(app->segments, s);
            if (s.color_idx > max_color) max_color = s.color_idx;
        }
    }
    fclose(f);

    if (app->segments->len > 0) {
        app->active_seg_idx = (int)app->segments->len - 1;
        app->next_color_idx = (max_color + 1) % NUM_SEGMENT_COLORS;
    }
}

static gboolean has_zcut_suffix(const char *path) {
    if (!path) return FALSE;
    size_t len = strlen(path);
    return (len > 5 && g_ascii_strcasecmp(path + len - 5, ".zcut") == 0);
}

/* Разрешение пути: если передан .zcut, возвращаем путь к связанному видеофайлу */
char *resolve_media_path(const char *input_path) {
    if (!input_path || !g_file_test(input_path, G_FILE_TEST_IS_REGULAR)) return NULL;

    if (has_zcut_suffix(input_path)) {
        size_t len = strlen(input_path);
        char *candidate = g_strndup(input_path, len - 5);
        if (g_file_test(candidate, G_FILE_TEST_IS_REGULAR)) {
            return candidate;
        }
        g_free(candidate);

        FILE *f = fopen(input_path, "r");
        if (f) {
            char line[1024];
            char *dir = g_path_get_dirname(input_path);
            while (fgets(line, sizeof(line), f)) {
                if (g_str_has_prefix(line, "# file: ")) {
                    char *fname = g_strstrip(line + 8);
                    if (*fname == '\0' || strchr(fname, '/') != NULL ||
                        strcmp(fname, ".") == 0 || strcmp(fname, "..") == 0) {
                        continue;
                    }
                    char *full = g_build_filename(dir, fname, NULL);
                    if (g_file_test(full, G_FILE_TEST_IS_REGULAR)) {
                        fclose(f);
                        g_free(dir);
                        return full;
                    }
                    g_free(full);
                }
            }
            g_free(dir);
            fclose(f);
        }
        return NULL;
    }

    return g_strdup(input_path);
}

/* Валидация и обрезка сегментов (например, загруженных из .zcut) по реальной длительности файла */
gboolean clamp_segments_to_duration(AppState *app) {
    if (app->duration <= 0.0 || app->segments->len == 0) return FALSE;

    gboolean updated = FALSE;
    guint i = 0;
    while (i < app->segments->len) {
        Segment *s = &g_array_index(app->segments, Segment, i);
        if (!isfinite(s->start) || s->start < 0.0) {
            s->start = 0.0;
            updated = TRUE;
        }
        if (s->start >= app->duration - 0.001) {
            g_array_remove_index(app->segments, i);
            if (app->active_seg_idx == (int)i) {
                app->active_seg_idx = (int)i - 1;
            } else if (app->active_seg_idx > (int)i) {
                app->active_seg_idx--;
            }
            updated = TRUE;
            continue;
        }
        if (!s->has_explicit_end) {
            if (fabs(s->end - app->duration) > 1e-6) {
                s->end = app->duration;
                updated = TRUE;
            }
        } else {
            if (!isfinite(s->end) || s->end > app->duration) {
                s->end = app->duration;
                updated = TRUE;
            }
            if (s->end <= s->start + 0.001) {
                g_array_remove_index(app->segments, i);
                if (app->active_seg_idx == (int)i) {
                    app->active_seg_idx = (int)i - 1;
                } else if (app->active_seg_idx > (int)i) {
                    app->active_seg_idx--;
                }
                updated = TRUE;
                continue;
            }
        }
        i++;
    }

    if (app->segments->len == 0) {
        app->active_seg_idx = -1;
    } else if (app->active_seg_idx < 0 || app->active_seg_idx >= (int)app->segments->len) {
        app->active_seg_idx = (int)app->segments->len - 1;
    }

    return updated;
}

void update_range_label(AppState *app) {
    char t_in[32], t_out[32], text[128];
    if (app->active_seg_idx >= 0 && app->active_seg_idx < (int)app->segments->len) {
        Segment s = g_array_index(app->segments, Segment, app->active_seg_idx);
        format_time(s.start, t_in, sizeof(t_in));
        if (s.has_explicit_end) {
            format_time(s.end, t_out, sizeof(t_out));
            snprintf(text, sizeof(text), "Сегмент #%d: %s → %s", app->active_seg_idx + 1, t_in, t_out);
        } else {
            snprintf(text, sizeof(text), "Сегмент #%d: %s → Конец", app->active_seg_idx + 1, t_in);
        }
    } else {
        snprintf(text, sizeof(text), "Нет активного сегмента");
    }
    gtk_label_set_text(GTK_LABEL(app->lbl_range), text);
    update_move_buttons(app);
    redraw_timeline(app);
}

/* Выделение конкретного сегмента в списке и UI без пересоздания модели */
void select_segment_by_index(AppState *app, int idx) {
    if (idx < 0 || idx >= (int)app->segments->len) return;
    if (app->active_seg_idx == idx) return;

    app->active_seg_idx = idx;
    GtkTreeSelection *sel = gtk_tree_view_get_selection(GTK_TREE_VIEW(app->seg_view));
    g_signal_handlers_block_by_func(sel, G_CALLBACK(on_segment_selection_changed), app);

    GtkTreePath *path = gtk_tree_path_new_from_indices(idx, -1);
    if (path) {
        gtk_tree_selection_select_path(sel, path);
        gtk_tree_view_scroll_to_cell(GTK_TREE_VIEW(app->seg_view), path, NULL, FALSE, 0.0, 0.0);
        gtk_tree_path_free(path);
    }

    g_signal_handlers_unblock_by_func(sel, G_CALLBACK(on_segment_selection_changed), app);
    update_range_label(app);
}

/* Синхронизация списка GtkListStore с массивом segments, выделение активного и (опционально) автосохранение */
void sync_segment_list(AppState *app, gboolean save_to_disk) {
    GtkTreeSelection *sel = gtk_tree_view_get_selection(GTK_TREE_VIEW(app->seg_view));
    g_signal_handlers_block_by_func(sel, G_CALLBACK(on_segment_selection_changed), app);

    gtk_list_store_clear(app->seg_store);
    GtkTreeIter active_iter;
    gboolean has_active_iter = FALSE;

    double total_dur = 0.0;

    for (guint i = 0; i < app->segments->len; i++) {
        Segment s = g_array_index(app->segments, Segment, i);
        if (s.end > s.start) {
            total_dur += (s.end - s.start);
        }

        SegColor c = SEGMENT_COLORS[safe_color_idx(s.color_idx)];
        char hex[16];
        snprintf(hex, sizeof(hex), "#%02X%02X%02X",
                 (int)(c.r * 255), (int)(c.g * 255), (int)(c.b * 255));

        char t1[32], t2[32], markup[256];
        format_time(s.start, t1, sizeof(t1));
        if (s.has_explicit_end) {
            format_time(s.end, t2, sizeof(t2));
            snprintf(markup, sizeof(markup), "<span foreground='%s'>■</span> #%u: %s → %s",
                     hex, i + 1, t1, t2);
        } else {
            snprintf(markup, sizeof(markup), "<span foreground='%s'>■</span> #%u: %s → Конец",
                     hex, i + 1, t1);
        }

        GtkTreeIter iter;
        gtk_list_store_append(app->seg_store, &iter);
        gtk_list_store_set(app->seg_store, &iter, 0, markup, -1);

        if ((int)i == app->active_seg_idx) {
            active_iter = iter;
            has_active_iter = TRUE;
        }
    }

    if (app->lbl_seg_header) {
        if (app->segments->len > 0) {
            char total_buf[32], header_text[128];
            format_time(total_dur, total_buf, sizeof(total_buf));
            snprintf(header_text, sizeof(header_text), "Сегменты (%u) • Итого: %s",
                     app->segments->len, total_buf);
            gtk_label_set_text(GTK_LABEL(app->lbl_seg_header), header_text);
        } else {
            gtk_label_set_text(GTK_LABEL(app->lbl_seg_header), "Сегменты для экспорта:");
        }
    }

    if (has_active_iter) {
        gtk_tree_selection_select_iter(sel, &active_iter);
        GtkTreePath *path = gtk_tree_model_get_path(GTK_TREE_MODEL(app->seg_store), &active_iter);
        if (path) {
            gtk_tree_view_scroll_to_cell(GTK_TREE_VIEW(app->seg_view), path, NULL, FALSE, 0.0, 0.0);
            gtk_tree_path_free(path);
        }
    }

    g_signal_handlers_unblock_by_func(sel, G_CALLBACK(on_segment_selection_changed), app);

    update_range_label(app);
    if (save_to_disk) {
        save_segments_file(app);
    }
}

/* Поиск сегмента, в который попадает указанная позиция */
int find_segment_at_pos(AppState *app, double pos) {
    for (guint i = 0; i < app->segments->len; i++) {
        Segment s = g_array_index(app->segments, Segment, i);
        if (pos >= s.start - 0.001 && pos <= s.end + 0.001) {
            return (int)i;
        }
    }
    return -1;
}

/* Умная кнопка Начало [I] */
void on_set_in(GtkButton *btn G_GNUC_UNUSED, AppState *app) {
    if (!app->current_file || app->duration <= 0.0) return;
    double pos = app->current_pos;
    const double eps = 0.05;

    if (pos >= app->duration - 0.001) return;

    /* 1. Если сегментов ещё нет -> создаём первый [pos .. duration] */
    if (app->segments->len == 0) {
        Segment s = {pos, app->duration, FALSE, alloc_next_color(app)};
        g_array_append_val(app->segments, s);
        app->active_seg_idx = 0;
        sync_segment_list(app, TRUE);
        return;
    }

    /* 2. Если курсор на границе или после конца закрытого активного сегмента -> открываем новый сегмент */
    if (app->active_seg_idx >= 0 && app->active_seg_idx < (int)app->segments->len) {
        Segment *act = &g_array_index(app->segments, Segment, app->active_seg_idx);
        if (act->has_explicit_end && pos >= act->end - eps && pos > act->start + eps) {
            Segment s = {pos, app->duration, FALSE, alloc_next_color(app)};
            g_array_append_val(app->segments, s);
            app->active_seg_idx = (int)app->segments->len - 1;
            sync_segment_list(app, TRUE);
            return;
        }
        /* 3. Приоритет активному сегменту, если курсор внутри него */
        if (pos >= act->start - 0.001 && pos < act->end - 0.001) {
            act->start = pos;
            sync_segment_list(app, TRUE);
            return;
        }
    }

    /* 4. Если курсор внутри другого существующего сегмента -> редактируем его начало */
    int hover_idx = find_segment_at_pos(app, pos);
    if (hover_idx >= 0) {
        Segment *seg = &g_array_index(app->segments, Segment, hover_idx);
        if (pos < seg->end - 0.001) {
            seg->start = pos;
            app->active_seg_idx = hover_idx;
            sync_segment_list(app, TRUE);
            return;
        }
    }

    /* 5. Если в списке выбран сегмент и курсор левее его конца -> меняем начало выбранного */
    if (app->active_seg_idx >= 0 && app->active_seg_idx < (int)app->segments->len) {
        Segment *act = &g_array_index(app->segments, Segment, app->active_seg_idx);
        if (pos < act->end - 0.001) {
            act->start = pos;
            sync_segment_list(app, TRUE);
            return;
        }
    }

    /* 6. В остальных случаях открываем новый сегмент */
    Segment s = {pos, app->duration, FALSE, alloc_next_color(app)};
    g_array_append_val(app->segments, s);
    app->active_seg_idx = (int)app->segments->len - 1;
    sync_segment_list(app, TRUE);
}

/* Умная кнопка Конец [O] */
void on_set_out(GtkButton *btn G_GNUC_UNUSED, AppState *app) {
    if (!app->current_file || app->duration <= 0.0) return;
    double pos = app->current_pos;

    /* 1. Если сегментов ещё нет -> создаём [0.0 .. pos] */
    if (app->segments->len == 0) {
        if (pos <= 0.001) return;
        Segment s = {0.0, pos, TRUE, alloc_next_color(app)};
        g_array_append_val(app->segments, s);
        app->active_seg_idx = 0;
        sync_segment_list(app, TRUE);
        return;
    }

    /* 2. Приоритет активному сегменту, если курсор внутри него и правее начала */
    if (app->active_seg_idx >= 0 && app->active_seg_idx < (int)app->segments->len) {
        Segment *act = &g_array_index(app->segments, Segment, app->active_seg_idx);
        if (pos > act->start + 0.001 && pos <= act->end + 0.001) {
            act->end = pos;
            act->has_explicit_end = TRUE;
            sync_segment_list(app, TRUE);
            return;
        }
    }

    /* 3. Если курсор внутри другого сегмента и правее его начала -> закрываем/меняем этот сегмент */
    int hover_idx = find_segment_at_pos(app, pos);
    if (hover_idx >= 0) {
        Segment *seg = &g_array_index(app->segments, Segment, hover_idx);
        if (pos > seg->start + 0.001) {
            seg->end = pos;
            seg->has_explicit_end = TRUE;
            app->active_seg_idx = hover_idx;
            sync_segment_list(app, TRUE);
            return;
        }
    }

    /* 4. Редактируем текущий активный сегмент, если pos > start */
    if (app->active_seg_idx >= 0 && app->active_seg_idx < (int)app->segments->len) {
        Segment *act = &g_array_index(app->segments, Segment, app->active_seg_idx);
        if (pos > act->start + 0.001) {
            act->end = pos;
            act->has_explicit_end = TRUE;
            sync_segment_list(app, TRUE);
            return;
        }
    }
}

/* Кнопка принудительного создания нового сегмента */
void on_new_segment(GtkButton *btn G_GNUC_UNUSED, AppState *app) {
    if (!app->current_file || app->duration <= 0.0) return;
    if (app->current_pos >= app->duration - 0.001) return;
    Segment s = {app->current_pos, app->duration, FALSE, alloc_next_color(app)};
    g_array_append_val(app->segments, s);
    app->active_seg_idx = (int)app->segments->len - 1;
    sync_segment_list(app, TRUE);
}

void on_del_segment(GtkButton *btn G_GNUC_UNUSED, AppState *app) {
    if (app->active_seg_idx >= 0 && app->active_seg_idx < (int)app->segments->len) {
        g_array_remove_index(app->segments, app->active_seg_idx);
        if (app->segments->len == 0) {
            app->active_seg_idx = -1;
            stop_play_segments_mode(app);
        } else if (app->active_seg_idx >= (int)app->segments->len) {
            app->active_seg_idx = (int)app->segments->len - 1;
        }
        sync_segment_list(app, TRUE);
    }
}

/* Перемещение выбранного сегмента вверх по списку (меняет порядок предпросмотра и экспорта) */
void on_move_segment_up(GtkButton *btn G_GNUC_UNUSED, AppState *app) {
    int idx = app->active_seg_idx;
    if (idx <= 0 || idx >= (int)app->segments->len) return;

    Segment *a = &g_array_index(app->segments, Segment, idx - 1);
    Segment *b = &g_array_index(app->segments, Segment, idx);
    Segment tmp = *a;
    *a = *b;
    *b = tmp;

    app->active_seg_idx = idx - 1;
    sync_segment_list(app, TRUE);
}

/* Перемещение выбранного сегмента вниз по списку (меняет порядок предпросмотра и экспорта) */
void on_move_segment_down(GtkButton *btn G_GNUC_UNUSED, AppState *app) {
    int idx = app->active_seg_idx;
    if (idx < 0 || idx + 1 >= (int)app->segments->len) return;

    Segment *a = &g_array_index(app->segments, Segment, idx);
    Segment *b = &g_array_index(app->segments, Segment, idx + 1);
    Segment tmp = *a;
    *a = *b;
    *b = tmp;

    app->active_seg_idx = idx + 1;
    sync_segment_list(app, TRUE);
}

/* Выбор сегмента кликом в списке */
void on_segment_selection_changed(GtkTreeSelection *sel, AppState *app) {
    GtkTreeIter iter;
    GtkTreeModel *model;
    if (gtk_tree_selection_get_selected(sel, &model, &iter)) {
        GtkTreePath *path = gtk_tree_model_get_path(model, &iter);
        app->active_seg_idx = gtk_tree_path_get_indices(path)[0];
        gtk_tree_path_free(path);
        update_range_label(app);
    }
}

/* Двойной клик по сегменту в списке -> перемотка на его начало */
void on_segment_row_activated(GtkTreeView *tree_view G_GNUC_UNUSED, GtkTreePath *path,
                              GtkTreeViewColumn *column G_GNUC_UNUSED, AppState *app) {
    int idx = gtk_tree_path_get_indices(path)[0];
    if (idx >= 0 && idx < (int)app->segments->len) {
        app->active_seg_idx = idx;
        Segment s = g_array_index(app->segments, Segment, idx);
        app->skip_cooldown_until = g_get_monotonic_time() / 1e6 + 0.15;
        seek_to_time(app, s.start, TRUE);
        update_range_label(app);
    }
}
