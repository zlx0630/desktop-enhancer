//! 消息规则只使用调用当时的 KDE 数据，不另存用户通知。
#[cxx::bridge(namespace = "island")]
mod ffi {
    /// 来自共享任务源的可用窗口。
    struct Candidate {
        /// 源任务模型行号，限当前同步调用使用。
        row: i32,
        /// 桌面应用标识，可能包含 .desktop 后缀。
        app_id: String,
        /// 桌面应用名称，不含窗口标题。
        app_name: String,
        /// 窗口是否正在请求用户关注。
        attention: bool,
        /// 窗口是否已经激活。
        active: bool,
        /// 最近激活的毫秒时间戳，零表示当前会话无记录。
        activated_ms: i64,
    }

    /// 需要由 Plasma 原生通知窗口处理的特征。
    struct Notice {
        /// 仅普通消息允许替换原生弹窗。
        message: bool,
        /// 紧急提醒需要原生交互。
        critical: bool,
        /// 包括回复按钮和应用自定义动作。
        interactive: bool,
        /// 常驻或禁止超时。
        persistent: bool,
        /// KDE 正在抑制通知。
        inhibited: bool,
        /// 是否至少提供标题或正文。
        has_text: bool,
    }

    extern "Rust" {
        fn plain(input: &str) -> String;
        fn eligible(notice: &Notice) -> bool;
        fn select_window(entry: &str, name: &str, candidates: &[Candidate]) -> i32;
        fn unread(read: bool, timestamp_ms: i64, last_read_ms: i64) -> bool;
        fn next_count(count: i32, previous: &str, incoming: &str, same_id: bool) -> i32;
        fn scroll_ms(overflow: i32) -> i32;
        fn display_ms(scroll: i32) -> i32;
    }
}

/// 判断原生弹窗能否替换为胶囊。
/// @param notice KDE 过滤后的通知特征。
/// @return 复杂、常驻、紧急和无内容的通知返回 false。
fn eligible(notice: &ffi::Notice) -> bool {
    notice.message
        && notice.has_text
        && !notice.critical
        && !notice.interactive
        && !notice.persistent
        && !notice.inhibited
}

/// 生成单行纯文本，仅解码原组件支持的实体，不加载外部链接或图片。
/// @param input 通知摘要或正文。
/// @return 去除标签并合并空白后的字符串。
fn plain(input: &str) -> String {
    // 1. 按 UTF-8 字符边界跳过完整标签，保留没有结束符的文字。
    let mut text = String::with_capacity(input.len());
    let mut rest = input;
    while let Some((before, tail)) = rest.split_once('<') {
        let Some((_, after)) = tail.split_once('>') else {
            break;
        };
        text.push_str(before);
        text.push(' ');
        rest = after;
    }
    text.push_str(rest);
    // 2. 去掉标签后再还原转义符，避免误删用户输入的尖括号。
    let decoded = text
        .replace("&lt;", "<")
        .replace("&gt;", ">")
        .replace("&quot;", "\"")
        .replace("&amp;", "&");
    let mut output = String::with_capacity(decoded.len());
    for word in decoded.split_whitespace() {
        if !output.is_empty() {
            output.push(' ');
        }
        output.push_str(word);
    }
    output
}

/// 统一任务标识。
/// @param value 桌面文件名或应用名称。
/// @return 去除首尾空白和一个桌面文件后缀的小写标识。
fn normalized(value: &str) -> String {
    let mut id = value.trim().to_lowercase();
    if id.ends_with(".desktop") {
        id.truncate(id.len() - ".desktop".len());
    }
    id
}

/// 从所有桌面和屏幕中选取应用窗口。
/// @param entry 通知声明的桌面文件标识。
/// @param name 应用名，缺少桌面标识时用于精确回退。
/// @param candidates 原模型窗口列表，保留行号且不依赖排序。
/// @return 原始行号，未找到时返回 -1。
fn select_window(entry: &str, name: &str, candidates: &[ffi::Candidate]) -> i32 {
    // 1. 标识优先于应用名，名称不允许子串匹配。
    let entry = normalized(entry);
    let name = normalized(name);
    let mut best = -1;
    let mut best_rank = (false, false, false, 0);
    for window in candidates {
        let id = normalized(&window.app_id);
        let exact = !entry.is_empty() && entry == id;
        if !exact && (name.is_empty() || (name != id && name != normalized(&window.app_name))) {
            continue;
        }
        // 2. 同一应用优先需要关注的窗口，再看焦点。并列保留最近使用的一项。
        let rank = (exact, window.attention, window.active, window.activated_ms);
        if best < 0 || rank > best_rank {
            best = window.row;
            best_rank = rank;
        }
    }
    best
}

/// 统一未读筛选与绿点显示规则。
/// @param read 单条已读标志。
/// @param timestamp_ms 更新时间或创建时间，单位毫秒。
/// @param last_read_ms KDE 全部已读时间，单位毫秒。
/// @return 晚于截止时间且未单独读过时返回 true。
fn unread(read: bool, timestamp_ms: i64, last_read_ms: i64) -> bool {
    !read && timestamp_ms > last_read_ms
}

/// 同一应用连续通知合并计数。
/// @param count 当前预览数量，收起时为零。
/// @param previous 上次应用标识。
/// @param incoming 新应用标识。
/// @param same_id 是否更新原通知。
/// @return 新一批从一开始，重复更新不累加。
fn next_count(count: i32, previous: &str, incoming: &str, same_id: bool) -> i32 {
    if count <= 0 || previous != incoming {
        1
    } else {
        count.saturating_add(i32::from(!same_id))
    }
}

/// 计算每秒 48 像素的匀速滚动时长。
/// @param overflow 超出显示范围的像素数。
/// @return 毫秒数，至少 350 毫秒。
fn scroll_ms(overflow: i32) -> i32 {
    ((i64::from(overflow) * 1000 + 47) / 48).clamp(350, i64::from(i32::MAX)) as i32
}

/// 给消息展示留出头尾停顿时间。
/// @param scroll 正文滚动毫秒数。
/// @return 自动收起前的展示时长，范围 8 到 20 秒。
fn display_ms(scroll: i32) -> i32 {
    scroll.saturating_add(2800).clamp(8000, 20000)
}

#[cfg(test)]
mod tests;
