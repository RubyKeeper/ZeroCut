#ifndef ZEROCUT_APP_H
#define ZEROCUT_APP_H

#include <gtk/gtk.h>
#include <mpv/client.h>

typedef struct {
    double start;
    double end;
    gboolean has_explicit_end;
    int color_idx;
} Segment;

typedef struct {
    double r;
    double g;
    double b;
} SegColor;

extern const SegColor SEGMENT_COLORS[];
extern const int NUM_SEGMENT_COLORS;

typedef struct {
    GtkWidget *window;
    GtkWidget *video_area;
    GtkWidget *timeline_area;
    GtkWidget *lbl_cur;
    GtkWidget *lbl_dur;
    GtkWidget *lbl_range;
    GtkWidget *btn_play;
    GtkWidget *btn_play_segs;
    GtkWidget *btn_mute;
    GtkWidget *btn_exp;
    GtkWidget *btn_move_up;
    GtkWidget *btn_move_down;
    GtkWidget *vol_scale;
    GtkListStore *seg_store;
    GtkWidget *seg_view;
    GtkWidget *lbl_seg_header;

    mpv_handle *mpv;
    gboolean mpv_initialized;
    volatile gint mpv_wakeup_pending;

    GArray *segments;
    int active_seg_idx;
    int next_color_idx;
    gboolean is_loading;
    gboolean is_exporting;
    gboolean play_segments_only;
    double skip_cooldown_until;

    /* Троттлинг перетаскивания таймлайна для плавного асинхронного seek */
    guint scrub_timer_id;
    double scrub_pending_target;
    gboolean has_scrub_pending;

    /* Отслеживание перехода по ключевым кадрам с авто-повтором при длинном GOP */
    int kf_seek_dir;
    double kf_seek_origin;
    double kf_seek_step;

    char *current_file;
    char *pending_file;
    char cli_path[4096];

    double duration;
    double current_pos;
    double volume;
    gboolean is_muted;
    gboolean is_seeking;
    gboolean is_paused;
} AppState;

/* segments.c */
void format_time(double sec, char *buf, size_t len);
gboolean files_are_same(const char *path_a, const char *path_b);
int safe_color_idx(int idx);
int alloc_next_color(AppState *app);
void save_segments_file(AppState *app);
void load_segments_file(AppState *app);
char *resolve_media_path(const char *input_path);
gboolean clamp_segments_to_duration(AppState *app);
void update_range_label(AppState *app);
void select_segment_by_index(AppState *app, int idx);
void sync_segment_list(AppState *app, gboolean save_to_disk);
int find_segment_at_pos(AppState *app, double pos);
void on_set_in(GtkButton *btn, AppState *app);
void on_set_out(GtkButton *btn, AppState *app);
void on_new_segment(GtkButton *btn, AppState *app);
void on_del_segment(GtkButton *btn, AppState *app);
void on_move_segment_up(GtkButton *btn, AppState *app);
void on_move_segment_down(GtkButton *btn, AppState *app);
void on_segment_selection_changed(GtkTreeSelection *sel, AppState *app);
void on_segment_row_activated(GtkTreeView *tree_view, GtkTreePath *path,
                              GtkTreeViewColumn *column, AppState *app);

/* timeline.c */
void redraw_timeline(AppState *app);
void timeline_cancel_scrub(AppState *app);
gboolean on_timeline_draw(GtkWidget *widget, cairo_t *cr, AppState *app);
gboolean on_timeline_press(GtkWidget *w, GdkEventButton *ev, AppState *app);
gboolean on_timeline_motion(GtkWidget *w, GdkEventMotion *ev, AppState *app);
gboolean on_timeline_release(GtkWidget *w, GdkEventButton *ev, AppState *app);

/* player.c */
void player_init_wakeup(AppState *app);
void player_shutdown(AppState *app);
void load_video(AppState *app, const char *filepath);
void seek_to_time(AppState *app, double target, gboolean exact);
void set_paused_state(AppState *app, gboolean paused);
void stop_play_segments_mode(AppState *app);
void toggle_play(AppState *app);
void seek_keyframe(AppState *app, gboolean forward);
void step_frame(AppState *app, gboolean forward);
void apply_volume(AppState *app, double new_vol);
void toggle_mute(AppState *app);
void on_play_clicked(GtkButton *btn, AppState *app);
void on_play_segs_toggled(GtkToggleButton *btn, AppState *app);
void on_prev_kf_clicked(GtkButton *btn, AppState *app);
void on_next_kf_clicked(GtkButton *btn, AppState *app);
void on_jump_seg_start(GtkButton *btn, AppState *app);
void on_jump_seg_end(GtkButton *btn, AppState *app);
void on_volume_changed(GtkRange *range, AppState *app);
void on_mute_clicked(GtkButton *btn, AppState *app);
gboolean on_video_press(GtkWidget *w, GdkEventButton *ev, AppState *app);
gboolean on_video_scroll(GtkWidget *w, GdkEventScroll *ev, AppState *app);
void on_video_realize(GtkWidget *widget, AppState *app);
void on_video_unrealize(GtkWidget *widget, AppState *app);

/* export.c */
void show_message(GtkWindow *parent, GtkMessageType type, const char *title, const char *msg);
void on_export_clicked(GtkButton *btn, AppState *app);

#endif /* ZEROCUT_APP_H */
