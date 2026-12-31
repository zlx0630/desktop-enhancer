#include <stdbool.h>
#include <gtk/gtk.h>
#include <gtk-layer-shell.h>

// 按值接收 Rust 的布局快照，防止未来 GTK 的枚举变动破坏跨语言结构。
_Static_assert(GTK_LAYER_SHELL_EDGE_LEFT == 0 && GTK_LAYER_SHELL_EDGE_RIGHT == 1 &&
               GTK_LAYER_SHELL_EDGE_TOP == 2 && GTK_LAYER_SHELL_EDGE_BOTTOM == 3 &&
               GTK_LAYER_SHELL_EDGE_ENTRY_NUMBER == 4, "Unsupported GtkLayerShellEdge layout");

typedef struct {
    /**
     * 对应 Rust 的 EdgePlan。已被有效表面占用的边清零，防止重复预留。
     */
    int px[GTK_LAYER_SHELL_EDGE_ENTRY_NUMBER];
} EdgePlan;

typedef EdgePlan (*PlanEdges)(const char *model, int width, int height, int gap);
typedef int (*LoadGap)(void);
typedef unsigned (*RetryDelay)(unsigned previous, bool failed);

static PlanEdges plan_edges;
static LoadGap load_gap;
static RetryDelay retry_delay;
/**
 * 进程启动时读取的统一边距，单位为逻辑像素。
 */
static int window_gap;
/**
 * 唯一待执行的 GLib 定时器，零表示当前未排队。
 */
static guint pending_check;
static gboolean check_edges(gpointer data);

/**
 * 合并唤醒与热插拔事件，等显示器信息稳定后再申请留白。
 */
static void schedule_check(void)
{
    if (pending_check) g_source_remove(pending_check);
    pending_check = g_timeout_add(750, check_edges, NULL);
}

/**
 * 将留白表面清为透明。
 * @param widget GTK 传入的边缘窗口
 * @param cr 该窗口的绘图上下文
 * @param data 未使用的信号附加数据
 * @return TRUE 阻止默认背景覆盖透明区域
 */
static gboolean transparent(GtkWidget *widget, cairo_t *cr, gpointer data)
{
    (void)widget;
    (void)data;
    cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
    cairo_paint(cr);
    return TRUE;
}

/**
 * 创建不可聚焦的透明占位窗口。
 * @param monitor 当前有效的显示器
 * @param edge 预留边缘
 * @param gap Rust 计算的独占区宽度，单位为逻辑像素
 * @return 映射失败或协议对象缺失时返回 FALSE，由下一轮修复
 */
static gboolean reserve_edge(GdkMonitor *monitor, GtkLayerShellEdge edge, int gap)
{
    // 1. 将透明窗口固定在指定屏幕的一条边上，优先保留顶栏占用的区域。
    //    左/右/底边整条铺满并拦截误点（不开启鼠标穿透），防止甩边操作点空导致当前窗口失焦。
    const bool stretch = (edge != GTK_LAYER_SHELL_EDGE_TOP);
    GtkWidget *widget = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    GtkWindow *window = GTK_WINDOW(widget);
    gtk_window_set_accept_focus(window, FALSE);
    g_object_set_data(G_OBJECT(window), "edge", GINT_TO_POINTER((int)edge + 1));
    gtk_layer_init_for_window(window);
    gtk_layer_set_namespace(window, "plasma-window-gaps");
    gtk_layer_set_monitor(window, monitor);
    gtk_layer_set_respect_close(window, TRUE);
    gtk_layer_set_layer(window, GTK_LAYER_SHELL_LAYER_BOTTOM);
    gtk_layer_set_keyboard_mode(window, GTK_LAYER_SHELL_KEYBOARD_MODE_NONE);
    gtk_layer_set_anchor(window, edge, TRUE);
    if (edge == GTK_LAYER_SHELL_EDGE_LEFT || edge == GTK_LAYER_SHELL_EDGE_RIGHT) {
        gtk_layer_set_anchor(window, GTK_LAYER_SHELL_EDGE_TOP, TRUE);
        gtk_layer_set_anchor(window, GTK_LAYER_SHELL_EDGE_BOTTOM, TRUE);
        gtk_window_set_default_size(window, gap, 0);
        gtk_widget_set_size_request(widget, gap, -1);
    } else if (edge == GTK_LAYER_SHELL_EDGE_BOTTOM) {
        gtk_layer_set_anchor(window, GTK_LAYER_SHELL_EDGE_LEFT, TRUE);
        gtk_layer_set_anchor(window, GTK_LAYER_SHELL_EDGE_RIGHT, TRUE);
        gtk_window_set_default_size(window, 0, gap);
        gtk_widget_set_size_request(widget, -1, gap);
    } else {
        gtk_window_set_default_size(window, gap, gap);
        gtk_widget_set_size_request(widget, gap, gap);
    }
    gtk_layer_set_exclusive_zone(window, gap);
    gtk_window_set_decorated(window, FALSE);
    gtk_widget_set_visual(widget, gdk_screen_get_rgba_visual(gtk_widget_get_screen(widget)));
    gtk_widget_set_app_paintable(widget, TRUE);
    g_signal_connect(widget, "draw", G_CALLBACK(transparent), NULL);
    gtk_widget_show(widget);

    // 2. 首次配置超时会取消映射，销毁无效窗口以便稍后重试。
    if (!gtk_widget_get_mapped(widget) || !gtk_layer_get_zwlr_layer_surface_v1(window)) {
        const char *model = gdk_monitor_get_model(monitor);
        g_warning("Failed to reserve edge %d on %s, retrying", edge, model ? model : "unknown display");
        gtk_widget_destroy(widget);
        return FALSE;
    }

    // 3. 顶边保持鼠标穿透以免影响顶部面板，左/右/底边接收误点但不抢焦点；意外消失时再检查边距。
    if (!stretch) gdk_window_set_pass_through(gtk_widget_get_window(widget), TRUE);
    g_signal_connect_swapped(widget, "unmap", G_CALLBACK(schedule_check), NULL);
    return TRUE;
}

/**
 * 型号在热插拔后补齐时直接更新既有表面，避免窗口抖动。
 * @param window 已映射的占位窗口
 * @param edge 对应的逻辑边缘
 * @param gap 更新后的预留量，单位为逻辑像素
 */
static void update_edge(GtkWindow *window, GtkLayerShellEdge edge, int gap)
{
    if (gtk_layer_get_exclusive_zone(window) == gap) return;
    gtk_layer_set_exclusive_zone(window, gap);
    if (edge == GTK_LAYER_SHELL_EDGE_LEFT || edge == GTK_LAYER_SHELL_EDGE_RIGHT) {
        gtk_widget_set_size_request(GTK_WIDGET(window), gap, -1);
        gtk_widget_queue_resize(GTK_WIDGET(window));
    } else if (edge == GTK_LAYER_SHELL_EDGE_BOTTOM) {
        gtk_widget_set_size_request(GTK_WIDGET(window), -1, gap);
        gtk_widget_queue_resize(GTK_WIDGET(window));
    } else {
        gtk_widget_set_size_request(GTK_WIDGET(window), gap, gap);
        gtk_window_resize(window, gap, gap);
    }
}

/**
 * 对本轮仍在线的每块屏幕单独核对独占区。
 * @param data 未使用的 GLib 定时器附加数据
 * @return 结束本次单次定时器，下一次检查由事件或退避触发
 */
static gboolean check_edges(gpointer data)
{
    (void)data;
    pending_check = 0;
    GdkDisplay *display = gdk_display_get_default();

    // 1. 按当前连接的屏幕记录四边状态，保留引用直到本轮检查结束。
    GHashTable *screens = g_hash_table_new_full(g_direct_hash, g_direct_equal, g_object_unref, g_free);
    for (int i = 0; i < gdk_display_get_n_monitors(display); i++) {
        GdkMonitor *monitor = gdk_display_get_monitor(display, i);
        GdkRectangle geo = {0, 0, 0, 0};
        gdk_monitor_get_geometry(monitor, &geo);
        EdgePlan *edges = g_new(EdgePlan, 1);
        *edges = plan_edges(gdk_monitor_get_model(monitor), geo.width, geo.height, window_gap);
        g_hash_table_insert(screens, g_object_ref(monitor), edges);
    }

    // 2. 清理断开的屏幕及失效或重复的窗口，保留每条边的有效预留。
    GList *windows = gtk_window_list_toplevels();
    for (GList *entry = windows; entry; entry = entry->next) {
        GtkWindow *window = GTK_WINDOW(entry->data);
        if (!gtk_layer_is_layer_window(window)) continue;
        GdkMonitor *monitor = gtk_layer_get_monitor(window);
        EdgePlan *edges = g_hash_table_lookup(screens, monitor);
        int stored = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(window), "edge")) - 1;
        GtkLayerShellEdge edge = (stored >= 0 && stored < GTK_LAYER_SHELL_EDGE_ENTRY_NUMBER)
            ? (GtkLayerShellEdge)stored : GTK_LAYER_SHELL_EDGE_ENTRY_NUMBER;
        if (!edges || edge == GTK_LAYER_SHELL_EDGE_ENTRY_NUMBER || !edges->px[edge]
                || !gtk_widget_get_mapped(GTK_WIDGET(window)) || !gtk_layer_get_zwlr_layer_surface_v1(window)) {
            g_signal_handlers_disconnect_by_func(window, G_CALLBACK(schedule_check), NULL);
            gtk_widget_destroy(GTK_WIDGET(window));
            continue;
        }
        update_edge(window, edge, edges->px[edge]);
        edges->px[edge] = 0;
    }
    g_list_free(windows);

    // 3. 只补缺边。创建期间若屏幕再次变化，下一轮按新布局检查。
    static guint retry_ms;
    gboolean failed = FALSE;
    for (int i = 0; !pending_check && i < gdk_display_get_n_monitors(display); i++) {
        GdkMonitor *monitor = gdk_display_get_monitor(display, i);
        EdgePlan *edges = g_hash_table_lookup(screens, monitor);
        if (!edges) {
            schedule_check();
            break;
        }
        for (GtkLayerShellEdge edge = 0; !pending_check && edge < GTK_LAYER_SHELL_EDGE_ENTRY_NUMBER; edge++) {
            if (edges->px[edge] && !reserve_edge(monitor, edge, edges->px[edge])) failed = TRUE;
        }
    }
    g_hash_table_unref(screens);

    // 4. 持续失败时逐步延长间隔，正常时不轮询。
    retry_ms = retry_delay(retry_ms, failed && !pending_check);
    if (retry_ms) pending_check = g_timeout_add(retry_ms, check_edges, NULL);
    return G_SOURCE_REMOVE;
}

/**
 * 为新连接的屏幕订阅型号更新。
 * @param display GTK 显示连接
 * @param monitor 已连接的屏幕
 * @param data 未使用的信号附加数据
 */
static void monitor_added(GdkDisplay *display, GdkMonitor *monitor, gpointer data)
{
    (void)display;
    (void)data;
    // 外屏型号和几何信息可能在热插拔事件之后才就绪。
    g_signal_connect_swapped(monitor, "notify::model", G_CALLBACK(schedule_check), NULL);
    g_signal_connect_swapped(monitor, "notify::geometry", G_CALLBACK(schedule_check), NULL);
    schedule_check();
}

static void config_changed(GFileMonitor *monitor, GFile *file, GFile *other,
                           GFileMonitorEvent event, gpointer data)
{
    (void)monitor; (void)file; (void)other; (void)data;
    if (event != G_FILE_MONITOR_EVENT_CHANGES_DONE_HINT
            && event != G_FILE_MONITOR_EVENT_CREATED
            && event != G_FILE_MONITOR_EVENT_MOVED_IN
            && event != G_FILE_MONITOR_EVENT_CHANGED) return;
    if (!load_gap) return;
    int next = load_gap();
    if (next != window_gap) {
        window_gap = next;
        schedule_check();
    }
}

/**
 * 在系统恢复后触发一次留白核对，睡眠前不重新创建窗口。
 * @param connection 系统总线连接
 * @param sender 发起休眠通知的服务
 * @param path 登录管理器对象路径
 * @param interface 登录管理器接口
 * @param signal 休眠状态变化信号
 * @param parameters 布尔参数为假时代表已恢复
 * @param data 未使用的订阅附加数据
 */
static void sleep_changed(GDBusConnection *connection, const char *sender, const char *path,
                          const char *interface, const char *signal, GVariant *parameters, gpointer data)
{
    (void)connection; (void)sender; (void)path; (void)interface; (void)signal; (void)data;
    gboolean sleeping;
    g_variant_get(parameters, "(b)", &sleeping);
    if (!sleeping) schedule_check();
}

/**
 * 在 Rust 主线程执行 GTK 事件循环。
 * @param gap 共享设置中的边距
 * @param plan 将当前显示器型号转换为四边预留量的 Rust 回调
 * @param retry 计算下一次失败重试间隔的 Rust 回调
 * @return 当前会话不支持 LayerShell 时返回失败，交由用户服务管理
 */
int run_gtk_edges(int gap, const char *config_path, PlanEdges plan, LoadGap reload, RetryDelay retry)
{
    // 1. 设置进程标识，供 KWin 脚本识别透明留白窗口。
    window_gap = gap;
    plan_edges = plan;
    load_gap = reload;
    retry_delay = retry;
    g_set_prgname("plasma-window-gaps");
    gdk_set_allowed_backends("wayland");
    gtk_init(NULL, NULL);
    if (!gtk_layer_is_supported()) return 1;

    // 2. 监听显示器变动，启动时一并检查已有屏幕。
    GdkDisplay *display = gdk_display_get_default();
    g_signal_connect(display, "monitor-added", G_CALLBACK(monitor_added), NULL);
    g_signal_connect_swapped(display, "monitor-removed", G_CALLBACK(schedule_check), NULL);
    for (int i = 0; i < gdk_display_get_n_monitors(display); i++) {
        monitor_added(display, gdk_display_get_monitor(display, i), NULL);
    }

    // 3. 唤醒时即使屏幕数量不变，也重新核对各屏留白。
    GDBusConnection *bus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, NULL, NULL);
    if (bus) {
        g_dbus_connection_signal_subscribe(bus, "org.freedesktop.login1", "org.freedesktop.login1.Manager",
            "PrepareForSleep", "/org/freedesktop/login1", NULL, G_DBUS_SIGNAL_FLAGS_NONE, sleep_changed, NULL, NULL);
    }

    // 4. 监听统一配置文件以支持边距热更新；监控句柄存活至进程退出。
    GFileMonitor *cfg_monitor = NULL;
    if (config_path && *config_path) {
        GFile *cfg = g_file_new_for_path(config_path);
        cfg_monitor = g_file_monitor_file(cfg, G_FILE_MONITOR_NONE, NULL, NULL);
        g_object_unref(cfg);
        if (cfg_monitor) g_signal_connect(cfg_monitor, "changed", G_CALLBACK(config_changed), NULL);
    }
    gtk_main();
    if (cfg_monitor) g_object_unref(cfg_monitor);
    return 0;
}
