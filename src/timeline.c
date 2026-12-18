#include "app.h"

void redraw_timeline(AppState *app) {
    if (app->timeline_area) {
        gtk_widget_queue_draw(app->timeline_area);
    }
}

void timeline_cancel_scrub(AppState *app) {
    if (app->scrub_timer_id > 0) {
        g_source_remove(app->scrub_timer_id);
        app->scrub_timer_id = 0;
    }
    app->has_scrub_pending = FALSE;
}

/* Отрисовка кастомного таймлайна с индивидуальными цветами сегментов */
gboolean on_timeline_draw(GtkWidget *widget, cairo_t *cr, AppState *app) {
    GtkAllocation alloc;
    gtk_widget_get_allocation(widget, &alloc);
    double w = alloc.width;
    double h = alloc.height;

    cairo_set_source_rgb(cr, 0.14, 0.14, 0.16);
    cairo_rectangle(cr, 0, 0, w, h);
    cairo_fill(cr);

    cairo_set_source_rgb(cr, 0.28, 0.28, 0.32);
    cairo_set_line_width(cr, 1.0);
    cairo_rectangle(cr, 0.5, 0.5, w - 1.0, h - 1.0);
    cairo_stroke(cr);

    if (app->duration <= 0.0) {
        return FALSE;
    }

    for (guint i = 0; i < app->segments->len; i++) {
        Segment s = g_array_index(app->segments, Segment, i);
        SegColor c = SEGMENT_COLORS[safe_color_idx(s.color_idx)];

        double st = CLAMP(s.start, 0.0, app->duration);
        double en = CLAMP(s.end, 0.0, app->duration);
        double x1 = (st / app->duration) * w;
        double x2 = (en / app->duration) * w;
        if (x2 < x1) { double tmp = x1; x1 = x2; x2 = tmp; }
        double seg_w = (x2 - x1 < 2.0) ? 2.0 : (x2 - x1);

        gboolean is_active = ((int)i == app->active_seg_idx);
        if (is_active) {
            cairo_set_source_rgba(cr, c.r, c.g, c.b, 0.58);
        } else {
            cairo_set_source_rgba(cr, c.r, c.g, c.b, 0.32);
        }
        cairo_rectangle(cr, x1, 2, seg_w, h - 4);
        cairo_fill(cr);

        if (is_active) {
            cairo_set_source_rgb(cr,
                                 MIN(1.0, c.r + 0.18),
                                 MIN(1.0, c.g + 0.18),
                                 MIN(1.0, c.b + 0.18));
            cairo_set_line_width(cr, 2.0);
        } else {
            cairo_set_source_rgba(cr, c.r, c.g, c.b, 0.85);
            cairo_set_line_width(cr, 1.0);
        }
        cairo_rectangle(cr, x1, 2, seg_w, h - 4);
        cairo_stroke(cr);

        /* Маркеры начала (зелёный) и конца (оранжевый) для активного сегмента */
        if (is_active) {
            cairo_set_source_rgb(cr, 0.20, 0.95, 0.40);
            cairo_set_line_width(cr, 2.0);
            cairo_move_to(cr, x1, 0);
            cairo_line_to(cr, x1, h);
            cairo_stroke(cr);

            cairo_set_source_rgb(cr, 0.95, 0.45, 0.25);
            cairo_move_to(cr, x2, 0);
            cairo_line_to(cr, x2, h);
            cairo_stroke(cr);
        }
    }

    cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.15);
    cairo_set_line_width(cr, 1.0);
    int ticks = 40;
    for (int i = 1; i < ticks; i++) {
        double tx = (w / ticks) * i;
        double tick_h = (i % 5 == 0) ? 8.0 : 4.0;
        cairo_move_to(cr, tx, 0);
        cairo_line_to(cr, tx, tick_h);
        cairo_stroke(cr);
    }

    double cur_x = (CLAMP(app->current_pos, 0.0, app->duration) / app->duration) * w;
    cairo_set_source_rgb(cr, 1.0, 1.0, 1.0);
    cairo_set_line_width(cr, 2.0);
    cairo_move_to(cr, cur_x, 0);
    cairo_line_to(cr, cur_x, h);
    cairo_stroke(cr);

    return FALSE;
}

static double mouse_x_to_time(AppState *app, double x) {
    GtkAllocation alloc;
    gtk_widget_get_allocation(app->timeline_area, &alloc);
    if (alloc.width <= 0 || app->duration <= 0.0) return 0.0;

    double ratio = CLAMP(x / (double)alloc.width, 0.0, 1.0);
    return ratio * app->duration;
}

static void update_ui_for_scrub(AppState *app, double target) {
    app->kf_seek_dir = 0;
    app->current_pos = target;

    char buf[32];
    format_time(target, buf, sizeof(buf));
    gtk_label_set_text(GTK_LABEL(app->lbl_cur), buf);
    redraw_timeline(app);

    /* При клике/перетаскивании по таймлайну выделяем сегмент под курсором */
    int hover_idx = find_segment_at_pos(app, target);
    if (hover_idx >= 0) {
        select_segment_by_index(app, hover_idx);
    }
}

static gboolean on_scrub_timer(gpointer data) {
    AppState *app = (AppState *)data;
    app->scrub_timer_id = 0;
    if (app->has_scrub_pending) {
        app->has_scrub_pending = FALSE;
        /* Во время перетаскивания используем быстрый асинхронный seek по ключевым кадрам */
        seek_to_time(app, app->scrub_pending_target, FALSE);
    }
    return G_SOURCE_REMOVE;
}

gboolean on_timeline_press(GtkWidget *w G_GNUC_UNUSED, GdkEventButton *ev, AppState *app) {
    if (ev->button == 1 && app->current_file && app->duration > 0.0) {
        app->is_seeking = TRUE;
        app->skip_cooldown_until = g_get_monotonic_time() / 1e6 + 0.15;
        timeline_cancel_scrub(app);

        double target = mouse_x_to_time(app, ev->x);
        update_ui_for_scrub(app, target);
        seek_to_time(app, target, TRUE);
        return TRUE;
    }
    return FALSE;
}

gboolean on_timeline_motion(GtkWidget *w G_GNUC_UNUSED, GdkEventMotion *ev, AppState *app) {
    if (app->is_seeking && app->current_file && app->duration > 0.0) {
        app->skip_cooldown_until = g_get_monotonic_time() / 1e6 + 0.15;
        double target = mouse_x_to_time(app, ev->x);
        update_ui_for_scrub(app, target);

        /* Коалесируем частые события движения мыши (не чаще ~30 раз/с) */
        app->scrub_pending_target = target;
        app->has_scrub_pending = TRUE;
        if (app->scrub_timer_id == 0) {
            app->scrub_timer_id = g_timeout_add(33, on_scrub_timer, app);
        }
        return TRUE;
    }
    return FALSE;
}

gboolean on_timeline_release(GtkWidget *w G_GNUC_UNUSED, GdkEventButton *ev, AppState *app) {
    if (ev->button == 1 && app->is_seeking) {
        app->is_seeking = FALSE;
        double target = app->has_scrub_pending ? app->scrub_pending_target : app->current_pos;
        timeline_cancel_scrub(app);
        if (app->current_file && app->duration > 0.0) {
            app->skip_cooldown_until = g_get_monotonic_time() / 1e6 + 0.15;
            /* По отпусканию кнопки выполняем точный exact-seek и синхронизируем позицию */
            seek_to_time(app, target, TRUE);
        }
        return TRUE;
    }
    return FALSE;
}
