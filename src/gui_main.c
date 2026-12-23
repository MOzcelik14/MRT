#include "common.h"
#include "token.h"
#include "lexer.h"
#include "parser.h"
#include "ast.h"
#include "array.h"
#include "value.h"
#include "environment.h"
#include "interpreter.h"
#include "error.h"
#include <gtk/gtk.h>

typedef enum {
    GUI_WIDGET_WINDOW,
    GUI_WIDGET_BOX,
    GUI_WIDGET_LABEL,
    GUI_WIDGET_INPUT,
    GUI_WIDGET_TEXTBOX,
    GUI_WIDGET_BUTTON,
    GUI_WIDGET_CHECKBOX,
    GUI_WIDGET_DROPDOWN,
    GUI_WIDGET_SEPARATOR
} GuiWidgetKind;

typedef struct {
    GuiWidgetKind kind;
    GtkWidget *widget;
    GtkWidget *box; /* For windows: vertical GtkBox container */
} GuiWidgetEntry;

typedef struct {
    Interpreter *interp;
    MrtFunction *callback;
} GuiCallbackData;

static GuiWidgetEntry *g_widgets = NULL;
static size_t g_widget_count = 0;
static size_t g_widget_cap = 0;

static GuiCallbackData **g_callbacks = NULL;
static size_t g_cb_count = 0;
static size_t g_cb_cap = 0;

static GMainLoop *g_main_loop = NULL;
static int g_open_windows = 0;

static int64_t gui_register_widget(GuiWidgetKind kind, GtkWidget *widget, GtkWidget *box) {
    if (g_widget_count >= g_widget_cap) {
        size_t nc = g_widget_cap < 16 ? 16 : g_widget_cap * 2;
        g_widgets = (GuiWidgetEntry *)mrt_realloc(g_widgets, nc * sizeof(GuiWidgetEntry));
        g_widget_cap = nc;
    }
    int64_t id = (int64_t)g_widget_count;
    g_widgets[g_widget_count].kind = kind;
    g_widgets[g_widget_count].widget = widget;
    g_widgets[g_widget_count].box = box;
    g_widget_count++;
    return id;
}

static GuiWidgetEntry *gui_get_widget(int64_t id) {
    if (id < 0 || (size_t)id >= g_widget_count) return NULL;
    return &g_widgets[id];
}

static void gui_invoke_task(Interpreter *interp, MrtFunction *fn) {
    if (!interp || !fn || !fn->body) return;
    Environment *prev = interp->environment;
    Environment *fn_env = env_new(fn->closure ? fn->closure : interp->globals);
    interp->environment = fn_env;
    EvalResult res = interpreter_eval_node(interp, fn->body);
    value_release(res.value);
    interp->environment = prev;
    env_release(fn_env);
}

static void on_button_clicked(GtkButton *btn, gpointer user_data) {
    (void)btn;
    GuiCallbackData *data = (GuiCallbackData *)user_data;
    if (data && data->callback) {
        gui_invoke_task(data->interp, data->callback);
    }
}

static gboolean on_window_close_request(GtkWindow *win, gpointer user_data) {
    (void)win;
    (void)user_data;
    g_open_windows--;
    if (g_open_windows <= 0 && g_main_loop && g_main_loop_is_running(g_main_loop)) {
        g_main_loop_quit(g_main_loop);
    }
    return FALSE;
}

/* MRT Builtins for Native GTK4 GUI */

static Value builtin_gui_window(size_t argc, Value *args, Interpreter *interp, bool *had_error) {
    if (argc < 1 || args[0].type != VAL_STRING) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_TYPE, "guiWindow() expects (string title[, int width, int height])");
        return value_none();
    }
    int width = (argc >= 2 && args[1].type == VAL_INT) ? (int)args[1].as.int_val : 480;
    int height = (argc >= 3 && args[2].type == VAL_INT) ? (int)args[2].as.int_val : 340;

    GtkWidget *win = gtk_window_new();
    gtk_window_set_title(GTK_WINDOW(win), args[0].as.string_val->chars);
    gtk_window_set_default_size(GTK_WINDOW(win), width, height);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_set_margin_top(box, 16);
    gtk_widget_set_margin_bottom(box, 16);
    gtk_widget_set_margin_start(box, 16);
    gtk_widget_set_margin_end(box, 16);
    gtk_window_set_child(GTK_WINDOW(win), box);

    g_signal_connect(win, "close-request", G_CALLBACK(on_window_close_request), NULL);
    g_open_windows++;

    return value_int(gui_register_widget(GUI_WIDGET_WINDOW, win, box));
}

static GuiWidgetEntry *gui_get_container(int64_t id) {
    GuiWidgetEntry *e = gui_get_widget(id);
    if (!e || !e->box) return NULL;
    return e;
}

static Value builtin_gui_row(size_t argc, Value *args, Interpreter *interp, bool *had_error) {
    if (argc != 1 || args[0].type != VAL_INT) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_TYPE, "guiRow() expects (parent)");
        return value_none();
    }
    GuiWidgetEntry *parent = gui_get_container(args[0].as.int_val);
    if (!parent) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_RUNTIME, "guiRow() invalid container handle");
        return value_none();
    }
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_box_append(GTK_BOX(parent->box), box);
    return value_int(gui_register_widget(GUI_WIDGET_BOX, box, box));
}

static Value builtin_gui_column(size_t argc, Value *args, Interpreter *interp, bool *had_error) {
    if (argc != 1 || args[0].type != VAL_INT) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_TYPE, "guiColumn() expects (parent)");
        return value_none();
    }
    GuiWidgetEntry *parent = gui_get_container(args[0].as.int_val);
    if (!parent) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_RUNTIME, "guiColumn() invalid container handle");
        return value_none();
    }
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_box_append(GTK_BOX(parent->box), box);
    return value_int(gui_register_widget(GUI_WIDGET_BOX, box, box));
}

static Value builtin_gui_separator(size_t argc, Value *args, Interpreter *interp, bool *had_error) {
    if (argc != 1 || args[0].type != VAL_INT) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_TYPE, "guiSeparator() expects (parent)");
        return value_none();
    }
    GuiWidgetEntry *parent = gui_get_container(args[0].as.int_val);
    if (!parent) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_RUNTIME, "guiSeparator() invalid container handle");
        return value_none();
    }
    GtkWidget *sep = gtk_separator_new(GTK_ORIENTATION_HORIZONTAL);
    gtk_box_append(GTK_BOX(parent->box), sep);
    return value_int(gui_register_widget(GUI_WIDGET_SEPARATOR, sep, NULL));
}

static Value builtin_gui_checkbox(size_t argc, Value *args, Interpreter *interp, bool *had_error) {
    if (argc < 2 || argc > 3 || args[0].type != VAL_INT) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_TYPE, "guiCheckBox() expects (parent, label[, checked])");
        return value_none();
    }
    GuiWidgetEntry *parent = gui_get_container(args[0].as.int_val);
    if (!parent) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_RUNTIME, "guiCheckBox() invalid container handle");
        return value_none();
    }
    char *lbl = value_to_string(args[1]);
    GtkWidget *cb = gtk_check_button_new_with_label(lbl);
    mrt_free(lbl);
    if (argc == 3) {
        gtk_check_button_set_active(GTK_CHECK_BUTTON(cb), value_is_truthy(args[2]));
    }
    gtk_box_append(GTK_BOX(parent->box), cb);
    return value_int(gui_register_widget(GUI_WIDGET_CHECKBOX, cb, NULL));
}

static Value builtin_gui_is_checked(size_t argc, Value *args, Interpreter *interp, bool *had_error) {
    if (argc != 1 || args[0].type != VAL_INT) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_TYPE, "guiIsChecked() expects (checkbox)");
        return value_none();
    }
    GuiWidgetEntry *w = gui_get_widget(args[0].as.int_val);
    if (!w || w->kind != GUI_WIDGET_CHECKBOX) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_RUNTIME, "guiIsChecked() invalid checkbox handle");
        return value_none();
    }
    return value_bool(gtk_check_button_get_active(GTK_CHECK_BUTTON(w->widget)) != FALSE);
}

static Value builtin_gui_set_checked(size_t argc, Value *args, Interpreter *interp, bool *had_error) {
    if (argc != 2 || args[0].type != VAL_INT) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_TYPE, "guiSetChecked() expects (checkbox, bool)");
        return value_none();
    }
    GuiWidgetEntry *w = gui_get_widget(args[0].as.int_val);
    if (!w || w->kind != GUI_WIDGET_CHECKBOX) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_RUNTIME, "guiSetChecked() invalid checkbox handle");
        return value_none();
    }
    gtk_check_button_set_active(GTK_CHECK_BUTTON(w->widget), value_is_truthy(args[1]));
    return value_none();
}

static Value builtin_gui_dropdown(size_t argc, Value *args, Interpreter *interp, bool *had_error) {
    if (argc != 2 || args[0].type != VAL_INT || args[1].type != VAL_ARRAY) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_TYPE, "guiDropdown() expects (parent, array_of_items)");
        return value_none();
    }
    GuiWidgetEntry *parent = gui_get_container(args[0].as.int_val);
    if (!parent) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_RUNTIME, "guiDropdown() invalid container handle");
        return value_none();
    }
    MrtArray *arr = args[1].as.array_val;
    char **items = (char **)mrt_calloc(arr->count + 1, sizeof(char *));
    for (size_t i = 0; i < arr->count; i++) {
        items[i] = value_to_string(arr->elements[i]);
    }
    items[arr->count] = NULL;
    GtkWidget *dd = gtk_drop_down_new_from_strings((const char *const *)items);
    for (size_t i = 0; i < arr->count; i++) {
        mrt_free(items[i]);
    }
    mrt_free(items);
    gtk_box_append(GTK_BOX(parent->box), dd);
    return value_int(gui_register_widget(GUI_WIDGET_DROPDOWN, dd, NULL));
}

static Value builtin_gui_get_selected_index(size_t argc, Value *args, Interpreter *interp, bool *had_error) {
    if (argc != 1 || args[0].type != VAL_INT) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_TYPE, "guiGetSelectedIndex() expects (dropdown)");
        return value_none();
    }
    GuiWidgetEntry *w = gui_get_widget(args[0].as.int_val);
    if (!w || w->kind != GUI_WIDGET_DROPDOWN) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_RUNTIME, "guiGetSelectedIndex() invalid dropdown handle");
        return value_none();
    }
    guint idx = gtk_drop_down_get_selected(GTK_DROP_DOWN(w->widget));
    return value_int(idx == GTK_INVALID_LIST_POSITION ? -1 : (int64_t)idx);
}

static Value builtin_gui_get_selected(size_t argc, Value *args, Interpreter *interp, bool *had_error) {
    if (argc != 1 || args[0].type != VAL_INT) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_TYPE, "guiGetSelected() expects (dropdown)");
        return value_none();
    }
    GuiWidgetEntry *w = gui_get_widget(args[0].as.int_val);
    if (!w || w->kind != GUI_WIDGET_DROPDOWN) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_RUNTIME, "guiGetSelected() invalid dropdown handle");
        return value_none();
    }
    GObject *item = gtk_drop_down_get_selected_item(GTK_DROP_DOWN(w->widget));
    if (item && GTK_IS_STRING_OBJECT(item)) {
        return value_string_from_cstr(gtk_string_object_get_string(GTK_STRING_OBJECT(item)));
    }
    return value_string_from_cstr("");
}

static Value builtin_gui_label(size_t argc, Value *args, Interpreter *interp, bool *had_error) {
    if (argc != 2 || args[0].type != VAL_INT) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_TYPE, "guiLabel() expects (parent, text)");
        return value_none();
    }
    GuiWidgetEntry *parent = gui_get_container(args[0].as.int_val);
    if (!parent) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_RUNTIME, "guiLabel() invalid container handle");
        return value_none();
    }
    char *text = value_to_string(args[1]);
    GtkWidget *lbl = gtk_label_new(text);
    mrt_free(text);
    gtk_label_set_xalign(GTK_LABEL(lbl), 0.0f);
    gtk_box_append(GTK_BOX(parent->box), lbl);
    return value_int(gui_register_widget(GUI_WIDGET_LABEL, lbl, NULL));
}

static Value builtin_gui_input(size_t argc, Value *args, Interpreter *interp, bool *had_error) {
    if (argc < 1 || argc > 2 || args[0].type != VAL_INT) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_TYPE, "guiInput() expects (parent[, string placeholder])");
        return value_none();
    }
    GuiWidgetEntry *parent = gui_get_container(args[0].as.int_val);
    if (!parent) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_RUNTIME, "guiInput() invalid container handle");
        return value_none();
    }
    GtkWidget *entry = gtk_entry_new();
    gtk_widget_set_hexpand(entry, TRUE);
    if (argc == 2 && args[1].type == VAL_STRING) {
        gtk_entry_set_placeholder_text(GTK_ENTRY(entry), args[1].as.string_val->chars);
    }
    gtk_box_append(GTK_BOX(parent->box), entry);
    return value_int(gui_register_widget(GUI_WIDGET_INPUT, entry, NULL));
}

static Value builtin_gui_textbox(size_t argc, Value *args, Interpreter *interp, bool *had_error) {
    if (argc != 1 || args[0].type != VAL_INT) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_TYPE, "guiTextBox() expects (parent)");
        return value_none();
    }
    GuiWidgetEntry *parent = gui_get_container(args[0].as.int_val);
    if (!parent) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_RUNTIME, "guiTextBox() invalid container handle");
        return value_none();
    }
    GtkWidget *scrolled = gtk_scrolled_window_new();
    gtk_widget_set_vexpand(scrolled, TRUE);
    GtkWidget *tv = gtk_text_view_new();
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(tv), GTK_WRAP_WORD_CHAR);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scrolled), tv);
    gtk_box_append(GTK_BOX(parent->box), scrolled);
    return value_int(gui_register_widget(GUI_WIDGET_TEXTBOX, tv, NULL));
}

static Value builtin_gui_button(size_t argc, Value *args, Interpreter *interp, bool *had_error) {
    if (argc != 3 || args[0].type != VAL_INT || args[2].type != VAL_FUNCTION) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_TYPE, "guiButton() expects (parent, text, task_callback)");
        return value_none();
    }
    GuiWidgetEntry *parent = gui_get_container(args[0].as.int_val);
    if (!parent) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_RUNTIME, "guiButton() invalid container handle");
        return value_none();
    }
    char *label = value_to_string(args[1]);
    GtkWidget *btn = gtk_button_new_with_label(label);
    mrt_free(label);

    GuiCallbackData *data = (GuiCallbackData *)mrt_malloc(sizeof(GuiCallbackData));
    data->interp = interp;
    data->callback = args[2].as.func_val;
    mrt_function_retain(data->callback);
    if (g_cb_count >= g_cb_cap) {
        size_t nc = g_cb_cap < 8 ? 8 : g_cb_cap * 2;
        g_callbacks = (GuiCallbackData **)mrt_realloc(g_callbacks, nc * sizeof(GuiCallbackData *));
        g_cb_cap = nc;
    }
    g_callbacks[g_cb_count++] = data;

    g_signal_connect(btn, "clicked", G_CALLBACK(on_button_clicked), data);
    gtk_box_append(GTK_BOX(parent->box), btn);
    return value_int(gui_register_widget(GUI_WIDGET_BUTTON, btn, NULL));
}

static Value builtin_gui_get_text(size_t argc, Value *args, Interpreter *interp, bool *had_error) {
    if (argc != 1 || args[0].type != VAL_INT) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_TYPE, "guiGetText() expects (widget)");
        return value_none();
    }
    GuiWidgetEntry *w = gui_get_widget(args[0].as.int_val);
    if (!w) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_RUNTIME, "guiGetText() invalid widget handle");
        return value_none();
    }
    if (w->kind == GUI_WIDGET_INPUT) {
        return value_string_from_cstr(gtk_editable_get_text(GTK_EDITABLE(w->widget)));
    }
    if (w->kind == GUI_WIDGET_LABEL) {
        return value_string_from_cstr(gtk_label_get_text(GTK_LABEL(w->widget)));
    }
    if (w->kind == GUI_WIDGET_TEXTBOX) {
        GtkTextBuffer *buf = gtk_text_view_get_buffer(GTK_TEXT_VIEW(w->widget));
        GtkTextIter start, end;
        gtk_text_buffer_get_bounds(buf, &start, &end);
        char *txt = gtk_text_buffer_get_text(buf, &start, &end, FALSE);
        Value v = value_string_from_cstr(txt ? txt : "");
        g_free(txt);
        return v;
    }
    return value_string_from_cstr("");
}

static Value builtin_gui_set_text(size_t argc, Value *args, Interpreter *interp, bool *had_error) {
    if (argc != 2 || args[0].type != VAL_INT) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_TYPE, "guiSetText() expects (widget, text)");
        return value_none();
    }
    GuiWidgetEntry *w = gui_get_widget(args[0].as.int_val);
    if (!w) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_RUNTIME, "guiSetText() invalid widget handle");
        return value_none();
    }
    char *txt = value_to_string(args[1]);
    if (w->kind == GUI_WIDGET_LABEL) {
        gtk_label_set_text(GTK_LABEL(w->widget), txt);
    } else if (w->kind == GUI_WIDGET_INPUT) {
        gtk_editable_set_text(GTK_EDITABLE(w->widget), txt);
    } else if (w->kind == GUI_WIDGET_TEXTBOX) {
        GtkTextBuffer *buf = gtk_text_view_get_buffer(GTK_TEXT_VIEW(w->widget));
        gtk_text_buffer_set_text(buf, txt, -1);
    } else if (w->kind == GUI_WIDGET_BUTTON) {
        gtk_button_set_label(GTK_BUTTON(w->widget), txt);
    }
    mrt_free(txt);
    return value_none();
}

static Value builtin_gui_alert(size_t argc, Value *args, Interpreter *interp, bool *had_error) {
    if (argc < 2 || args[0].type != VAL_INT) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_TYPE, "guiAlert() expects (window, message[, title])");
        return value_none();
    }
    GuiWidgetEntry *parent = gui_get_widget(args[0].as.int_val);
    GtkWindow *win = (parent && parent->kind == GUI_WIDGET_WINDOW) ? GTK_WINDOW(parent->widget) : NULL;
    char *msg = value_to_string(args[1]);
    char *title = (argc >= 3) ? value_to_string(args[2]) : mrt_strdup("MRT");

    GtkAlertDialog *dialog = gtk_alert_dialog_new("%s", title);
    gtk_alert_dialog_set_detail(dialog, msg);
    gtk_alert_dialog_show(dialog, win);
    g_object_unref(dialog);

    mrt_free(msg);
    mrt_free(title);
    return value_none();
}

static Value builtin_gui_run(size_t argc, Value *args, Interpreter *interp, bool *had_error) {
    if (argc != 1 || args[0].type != VAL_INT) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_TYPE, "guiRun() expects (window)");
        return value_none();
    }
    GuiWidgetEntry *w = gui_get_widget(args[0].as.int_val);
    if (!w || w->kind != GUI_WIDGET_WINDOW) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_RUNTIME, "guiRun() invalid window handle");
        return value_none();
    }
    gtk_window_present(GTK_WINDOW(w->widget));
    g_main_loop = g_main_loop_new(NULL, FALSE);
    g_main_loop_run(g_main_loop);
    g_main_loop_unref(g_main_loop);
    g_main_loop = NULL;
    return value_none();
}

static void gui_register_builtins(Environment *env) {
    env_define(env, "guiWindow", value_native_fn(builtin_gui_window));
    env_define(env, "guiRow", value_native_fn(builtin_gui_row));
    env_define(env, "guiColumn", value_native_fn(builtin_gui_column));
    env_define(env, "guiSeparator", value_native_fn(builtin_gui_separator));
    env_define(env, "guiLabel", value_native_fn(builtin_gui_label));
    env_define(env, "guiInput", value_native_fn(builtin_gui_input));
    env_define(env, "guiTextBox", value_native_fn(builtin_gui_textbox));
    env_define(env, "guiButton", value_native_fn(builtin_gui_button));
    env_define(env, "guiCheckBox", value_native_fn(builtin_gui_checkbox));
    env_define(env, "guiIsChecked", value_native_fn(builtin_gui_is_checked));
    env_define(env, "guiSetChecked", value_native_fn(builtin_gui_set_checked));
    env_define(env, "guiDropdown", value_native_fn(builtin_gui_dropdown));
    env_define(env, "guiGetSelected", value_native_fn(builtin_gui_get_selected));
    env_define(env, "guiGetSelectedIndex", value_native_fn(builtin_gui_get_selected_index));
    env_define(env, "guiGetText", value_native_fn(builtin_gui_get_text));
    env_define(env, "guiSetText", value_native_fn(builtin_gui_set_text));
    env_define(env, "guiAlert", value_native_fn(builtin_gui_alert));
    env_define(env, "guiRun", value_native_fn(builtin_gui_run));
}

static char *gui_read_file(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    rewind(f);
    if (sz < 0) {
        fclose(f);
        return NULL;
    }
    char *buf = (char *)mrt_malloc((size_t)sz + 1);
    size_t n = fread(buf, 1, (size_t)sz, f);
    buf[n] = '\0';
    fclose(f);
    return buf;
}

int main(int argc, char *argv[]) {
    if (argc < 2 || strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "-h") == 0) {
        printf("MRT GUI Runtime (%s) — Native GTK4 GUI runner for .mrt apps\n", MRT_VERSION);
        printf("Usage:\n  mrt-gui <app.mrt>\n");
        return argc < 2 ? 1 : 0;
    }
    if (strcmp(argv[1], "--version") == 0 || strcmp(argv[1], "-v") == 0) {
        printf("MRT-GUI %s\n", MRT_VERSION);
        return 0;
    }

    gtk_init();

    const char *filename = argv[1];
    char *source = gui_read_file(filename);
    if (!source) {
        fprintf(stderr, "Error: could not open file '%s'\n", filename);
        return 1;
    }

    Lexer lexer;
    lexer_init(&lexer, source, filename);
    TokenArray tokens = lexer_tokenize_all(&lexer);
    if (lexer.had_error) {
        token_array_free(&tokens);
        mrt_free(source);
        return 1;
    }

    Parser parser;
    parser_init(&parser, tokens, source, filename);
    ASTNode *ast = parser_parse(&parser);
    if (!ast) {
        parser_free(&parser);
        mrt_free(source);
        return 1;
    }

    Interpreter interp;
    interpreter_init(&interp, source, filename);
    gui_register_builtins(interp.globals);

    EvalResult res = interpreter_interpret(&interp, ast);
    int exit_code = (res.status == INTERP_ERROR) ? 1 : 0;
    value_release(res.value);

    for (size_t i = 0; i < g_cb_count; i++) {
        mrt_function_release(g_callbacks[i]->callback);
        mrt_free(g_callbacks[i]);
    }
    mrt_free(g_callbacks);
    mrt_free(g_widgets);

    interpreter_free(&interp);
    ast_free(ast);
    parser_free(&parser);
    mrt_free(source);
    return exit_code;
}
