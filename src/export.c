#include "app.h"

#include <unistd.h>
#include <stdio.h>

typedef struct {
    AppState *app;
    GPtrArray *argv;
    char *out_file;
    gboolean ok;
    gint exit_status;
    gchar *std_out;
    gchar *std_err;
    GError *error;
} ExportTask;

void show_message(GtkWindow *parent, GtkMessageType type, const char *title, const char *msg) {
    GtkWidget *dialog = gtk_message_dialog_new(parent, GTK_DIALOG_MODAL, type, GTK_BUTTONS_OK, "%s", title);
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(dialog), "%s", msg);
    gtk_dialog_run(GTK_DIALOG(dialog));
    gtk_widget_destroy(dialog);
}

static gboolean on_export_finished(gpointer data) {
    ExportTask *task = (ExportTask *)data;
    AppState *app = task->app;

    app->is_exporting = FALSE;
    if (app->btn_exp) {
        gtk_widget_set_sensitive(app->btn_exp, TRUE);
        gtk_button_set_label(GTK_BUTTON(app->btn_exp), "Экспорт (Lossless)");
    }

    if (!task->ok) {
        show_message(GTK_WINDOW(app->window), GTK_MESSAGE_ERROR, "Ошибка запуска CLI",
                     task->error ? task->error->message : "Неизвестная ошибка");
    } else {
        GError *wait_err = NULL;
        gboolean exited_ok = g_spawn_check_wait_status(task->exit_status, &wait_err);
        if (exited_ok && g_file_test(task->out_file, G_FILE_TEST_IS_REGULAR)) {
            show_message(GTK_WINDOW(app->window), GTK_MESSAGE_INFO, "Готово", task->out_file);
        } else {
            const char *detail = (task->std_err && *task->std_err)
                ? task->std_err
                : ((task->std_out && *task->std_out)
                   ? task->std_out
                   : (wait_err ? wait_err->message : "Неизвестная ошибка"));
            show_message(GTK_WINDOW(app->window), GTK_MESSAGE_ERROR, "Ошибка при экспорте", detail);
        }
        g_clear_error(&wait_err);
    }

    g_clear_error(&task->error);
    g_free(task->std_out);
    g_free(task->std_err);
    g_free(task->out_file);
    g_ptr_array_free(task->argv, TRUE);
    g_free(task);
    return G_SOURCE_REMOVE;
}

static gpointer export_thread_func(gpointer data) {
    ExportTask *task = (ExportTask *)data;
    task->ok = g_spawn_sync(
        NULL, (gchar **)task->argv->pdata, NULL, G_SPAWN_DEFAULT,
        NULL, NULL, &task->std_out, &task->std_err, &task->exit_status, &task->error
    );
    g_idle_add(on_export_finished, task);
    return NULL;
}

void on_export_clicked(GtkButton *btn G_GNUC_UNUSED, AppState *app) {
    if (!app->current_file || app->is_exporting) return;
    stop_play_segments_mode(app);

    if (access(app->cli_path, X_OK) != 0) {
        char *err = g_strdup_printf("Исполняемый файл не найден по пути:\n%s", app->cli_path);
        show_message(GTK_WINDOW(app->window), GTK_MESSAGE_ERROR, "CLI-модуль не найден", err);
        g_free(err);
        return;
    }

    GArray *export_segs = g_array_new(FALSE, FALSE, sizeof(Segment));
    if (app->segments->len > 0) {
        for (guint i = 0; i < app->segments->len; i++) {
            Segment s = g_array_index(app->segments, Segment, i);
            if (!s.has_explicit_end || (s.end - s.start) > 0.001) {
                g_array_append_val(export_segs, s);
            }
        }
    } else if (app->duration > 0.0) {
        Segment s = {0.0, app->duration, FALSE, 0};
        g_array_append_val(export_segs, s);
    }

    if (export_segs->len == 0) {
        show_message(GTK_WINDOW(app->window), GTK_MESSAGE_ERROR,
                     "Нет корректных сегментов",
                     "Добавьте хотя бы один сегмент ненулевой длительности.");
        g_array_free(export_segs, TRUE);
        return;
    }

    GtkWidget *dialog = gtk_file_chooser_dialog_new(
        "Сохранить обрезанный файл", GTK_WINDOW(app->window),
        GTK_FILE_CHOOSER_ACTION_SAVE,
        "_Отмена", GTK_RESPONSE_CANCEL,
        "_Сохранить", GTK_RESPONSE_ACCEPT, NULL
    );
    gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(dialog), TRUE);

    char *dir = g_path_get_dirname(app->current_file);
    char *base = g_path_get_basename(app->current_file);
    char *default_name = g_strdup_printf("cut_%s", base);
    gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(dialog), dir);
    gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(dialog), default_name);
    g_free(default_name);
    g_free(dir);
    g_free(base);

    if (gtk_dialog_run(GTK_DIALOG(dialog)) != GTK_RESPONSE_ACCEPT) {
        gtk_widget_destroy(dialog);
        g_array_free(export_segs, TRUE);
        return;
    }
    char *out_file = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(dialog));
    gtk_widget_destroy(dialog);

    if (files_are_same(app->current_file, out_file)) {
        show_message(GTK_WINDOW(app->window), GTK_MESSAGE_ERROR,
                     "Недопустимое имя файла",
                     "Нельзя перезаписывать исходный открытый файл. Выберите другое имя.");
        g_free(out_file);
        g_array_free(export_segs, TRUE);
        return;
    }

    GPtrArray *argv = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(argv, g_strdup(app->cli_path));
    g_ptr_array_add(argv, g_strdup("-i"));
    g_ptr_array_add(argv, g_strdup(app->current_file));
    g_ptr_array_add(argv, g_strdup("-o"));
    g_ptr_array_add(argv, g_strdup(out_file));

    for (guint i = 0; i < export_segs->len; i++) {
        Segment s = g_array_index(export_segs, Segment, i);
        g_ptr_array_add(argv, g_strdup("-start"));
        g_ptr_array_add(argv, g_strdup_printf("%.3f", s.start));
        if (s.has_explicit_end) {
            double dur = s.end - s.start;
            g_ptr_array_add(argv, g_strdup("-dur"));
            g_ptr_array_add(argv, g_strdup_printf("%.3f", dur));
        }
    }
    g_ptr_array_add(argv, NULL);
    g_array_free(export_segs, TRUE);

    ExportTask *task = g_new0(ExportTask, 1);
    task->app = app;
    task->argv = argv;
    task->out_file = out_file;

    app->is_exporting = TRUE;
    if (app->btn_exp) {
        gtk_widget_set_sensitive(app->btn_exp, FALSE);
        gtk_button_set_label(GTK_BUTTON(app->btn_exp), "Экспорт...");
    }

    GThread *th = g_thread_new("zerocut-export", export_thread_func, task);
    g_thread_unref(th);
}
