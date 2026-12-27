#include "client/messages.hpp"

#include "i18n.hpp"

namespace frt::client {
namespace {

struct Ent {
  const char* key;
  const char* zh;
  const char* en;
};

constexpr Ent kTable[] = {
    {"c.yes", "是", "yes"},
    {"c.no", "否", "no"},
    {"c.unknown", "未知", "unknown"},
    {"c.none", "无", "none"},
    {"c.none.paren", "(无)", "(none)"},
    {"c.target", "目标", "Target"},
    {"c.default", "默认", "default"},
    {"c.error", "错误", "Error"},

    {"c.cfg.not_found", "找不到客户端配置文件: {}", "client config not found: {}"},
    {"c.cfg.parse", "无法解析客户端配置 {}: {}", "cannot parse client config {}: {}"},
    {"c.cfg.read", "无法读取客户端配置 {}: {}", "cannot read client config {}: {}"},
    {"c.cfg.bad_lang", "客户端配置的语言不合法: {}", "invalid language in client config: {}"},

    {"c.http.network", "网络错误", "network error"},
    {"c.http.empty_address", "服务端地址为空", "server address is empty"},
    {"c.http.unix_path", "unix: 服务端地址需要 socket 路径", "unix: server needs a socket path"},
    {"c.http.https", "不支持 https://；请使用 http://127.0.0.1:<port> 或 unix:/path",
     "https:// is not supported; use http://127.0.0.1:<port> or unix:/path"},
    {"c.http.scheme", "服务端地址必须以 http:// 或 unix: 开头",
     "server address must start with http:// or unix:"},
    {"c.http.no_host", "服务端地址缺少主机名", "server address has no host"},
    {"c.http.bad_chars", "服务端地址包含非法字符", "server address contains invalid characters"},
    {"c.http.query", "服务端地址不能包含查询串或片段",
     "server address must not contain a query or fragment"},
    {"c.http.ipv6_unterminated", "服务端地址里的 IPv6 地址没有闭合",
     "unterminated IPv6 address in server address"},
    {"c.http.ipv6_chars", "IPv6 地址后存在非法字符", "invalid characters after IPv6 address"},
    {"c.http.ipv6_brackets", "IPv6 地址需放在方括号里，例如 http://[::1]:8080",
     "put IPv6 addresses in brackets, e.g. http://[::1]:8080"},
    {"c.http.bad_port", "端口不合法: {}", "invalid port: {}"},
    {"c.http.bad_json", "服务端返回了非法 JSON: {}", "invalid JSON response: {}"},
    {"c.http.request_failed", "请求失败", "request failed"},
    {"c.http.socket_too_long", "unix socket 路径过长", "unix socket path is too long"},
    {"c.http.connect_failed", "无法连接 {}", "cannot connect to {}"},
    {"c.http.resolve_failed", "无法解析主机 {}: {}", "cannot resolve {}: {}"},
    {"c.http.bad_response", "HTTP 响应格式错误: {}", "malformed HTTP response: {}"},
    {"c.http.response_too_large", "服务端响应过大", "server response is too large"},
    {"c.http.job_timeout", "任务 {} 超时", "job {} timed out"},
    {"c.http.no_files", "没有选择文件", "no files selected"},
    {"c.http.job_failed", "任务 {} 失败", "job {} failed"},
    {"c.http.open_failed", "无法打开 {}", "cannot open {}"},

    {"c.err.value", "{} 需要参数", "{} needs a value"},
    {"c.err.unknown_opt", "未知选项: {}", "unknown option: {}"},
    {"c.err.opt_no_value", "选项不接受参数: {}", "option does not take a value: {}"},
    {"c.err.bad_lang", "语言不合法: {}（可用 zh-CN、en-US、auto）",
     "invalid language: {} (use zh-CN, en-US or auto)"},
    {"c.err.request_failed", "请求失败", "request failed"},
    {"c.err.no_command", "没有指定命令", "no command specified"},
    {"c.err.server_address", "服务端地址「{}」不合法: {}", "invalid server address '{}': {}"},
    {"c.err.unknown_command", "未知命令: {}", "unknown command: {}"},
    {"c.progress.canceled", "已取消。", "Canceled."},
    {"c.err.usage", "错误: {}", "error: {}"},
    {"c.err.run_help", "运行 'fdroid-repo-client --help' 查看用法。",
     "Run 'fdroid-repo-client --help' for usage."},
    {"c.err.api_code", "错误 [{}]: {}", "error [{}]: {}"},
    {"c.err.api", "错误: {}", "error: {}"},
    {"c.err.no_files", "没有指定文件", "no files specified"},
    {"c.err.too_many_files", "文件太多：服务端一次最多接受 {} 个",
     "too many files: the server accepts at most {} per upload"},
    {"c.err.upload_too_large", "上传文件总大小超过服务端限制（{}）",
     "upload exceeds the server size limit ({})"},
    {"c.err.file_not_found", "文件不存在: {}", "file not found: {}"},
    {"c.err.file_directory", "不支持目录；请传单个文件: {}", "directories are not supported; pass individual files: {}"},
    {"c.err.file_regular", "不是普通文件: {}", "not a regular file: {}"},
    {"c.err.file_size", "无法读取 {} 的大小: {}", "cannot read file size for {}: {}"},
    {"c.err.file_name", "文件名不合法: {}", "invalid file name: {}"},
    {"c.err.invalid_upload_response", "上传响应缺少 upload_id 或 job_id",
     "upload response is missing upload_id or job_id"},
    {"c.err.invalid_publish_response", "发布响应缺少 job_id",
     "publish response is missing job_id"},
    {"c.err.preview_blocked", "预览被阻塞；请先修复阻塞问题再发布",
     "preview is blocked; fix blocking issues before publishing"},
    {"c.err.publish_canceled_ack", "发布已取消：未确认警告",
     "publish canceled; warnings were not acknowledged"},
    {"c.err.ack_required", "警告需要确认；请传入 --ack", "warnings need acknowledgement; pass --ack"},
    {"c.err.replace_canceled", "发布已取消：未确认同版本覆盖",
     "publish canceled; replacement not confirmed"},
    {"c.err.replace_hint", "同版本覆盖需要输入 {}；请传入 --typed {}",
     "same-version replacement requires typing {}; pass --typed {}"},
    {"c.err.replace_mismatch", "输入的内容与「{}」不一致", "typed text does not match \"{}\""},
    {"c.err.publish_canceled", "发布已取消", "publish canceled"},
    {"c.err.yes_required", "需要确认；请传入 --yes 进行发布",
     "confirmation required; pass --yes to publish"},
    {"c.err.info_args", "info 不接受参数", "info takes no arguments"},
    {"c.err.repos_args", "repos 不接受参数", "repos takes no arguments"},
    {"c.err.apps_args", "apps 不接受参数", "apps takes no arguments"},
    {"c.err.app_id", "app 需要一个 appid", "app needs an appid"},
    {"c.err.upload_no_files", "upload 至少需要一个文件", "upload needs at least one file"},
    {"c.err.uploads_args", "uploads 不接受参数", "uploads takes no arguments"},
    {"c.err.upload_show_id", "upload-show 需要一个上传 ID（或使用列表选择）",
     "upload-show needs an upload id (or choose from the list)"},
    {"c.err.preview_show_id", "preview show 需要一个预览 ID",
     "preview show needs a preview id"},
    {"c.err.preview_id", "preview 需要一个上传 ID、--app <appid> 或使用 'show <id>'",
     "preview requires an upload id, --app <appid> or 'show <id>'"},
    {"c.err.version_code_single", "--version-code 仅支持单个应用", "--version-code only supports a single app"},
    {"c.err.preview_id_empty", "--preview 需要 ID", "--preview needs an id"},
    {"c.err.publish_mutual", "--upload、--preview 和 --app 不能同时使用",
     "--upload, --preview and --app are mutually exclusive"},
    {"c.err.publish_preview_files", "--preview 不能与文件同时使用",
     "--preview cannot be combined with files"},
    {"c.err.publish_upload_files", "--upload 不能与文件同时使用",
     "--upload cannot be combined with files"},
    {"c.err.publish_input", "publish 需要文件、APK 路径、--app、--upload <id> 或 --preview <id>",
     "publish needs files, --app, --upload <id> or --preview <id>"},
    {"c.err.publish_target_scope", "--app/--version-code 只用于创建新预览",
     "--app/--version-code only apply when creating a new preview"},
    {"c.err.upload_id_empty", "--upload 需要 ID", "--upload needs an id"},
    {"c.err.job_id", "job 需要一个任务 ID", "job needs a job id"},
    {"c.err.metadata_need_sub", "metadata 需要子命令：show、edit、upload",
     "metadata needs a subcommand: show, edit, upload"},
    {"c.err.metadata_show_id", "metadata show 需要一个 appid",
     "metadata show needs an appid"},
    {"c.err.metadata_edit_args", "metadata edit 需要 <appid> [--name ...] ...",
     "metadata edit needs <appid> and at least one field option"},
    {"c.err.metadata_upload_args", "metadata upload 需要 <appid> <file.yml>",
     "metadata upload needs <appid> <file.yml>"},
    {"c.err.operation_canceled", "操作已取消。", "operation canceled."},

    {"c.progress.uploading_files", "上传 {} 个文件（{}）…", "Uploading {} file(s) ({})…"},
    {"c.progress.uploading", "已上传 {}", "Uploaded {}"},
    {"c.progress.upload_started", "上传 {} 已开始，等待扫描…",
     "Upload {} started; waiting for scan…"},
    {"c.progress.publishing", "发布中…", "Publishing…"},
    {"c.progress.published", "发布完成：{}", "Published: {}"},
    {"c.progress.metadata_saved", "metadata 已保存: {}", "metadata saved: {}"},

    {"c.prompt.hint_single", "↑/↓ 选择，Enter 确认，输入筛选，Esc 取消",
     "Up/Down select, Enter confirm, type to filter, Esc cancel"},
    {"c.prompt.hint_multi", "↑/↓ 移动，空格勾选，Enter 确认，输入筛选，Esc 取消",
     "Up/Down move, Space toggle, Enter confirm, type to filter, Esc cancel"},
    {"c.prompt.selected_count", "已选 {}/{}", "{} of {} selected"},
    {"c.prompt.total_count", "共 {} 项", "{} item(s)"},
    {"c.prompt.query_number", "编号: {}", "numbers: {}"},
    {"c.prompt.query_filter", "筛选: {}", "filter: {}"},
    {"c.prompt.no_match", "无匹配项", "no match"},
    {"c.prompt.window", "{}-{} / {}", "{}-{} / {}"},
    {"c.prompt.selected", "已选择: {}", "selected: {}"},
    {"c.prompt.no_choices", "没有可选项", "no choices available"},
    {"c.prompt.select", "请选择", "Select"},
    {"c.prompt.multi", "输入编号（空格/逗号分隔，all 全选）", "Enter numbers (space/comma separated, all for everything)"},
    {"c.prompt.invalid", "输入无效，请重试", "invalid selection, try again"},
    {"c.prompt.files", "文件路径（空格分隔）", "File paths (space separated)"},
    {"c.prompt.publish_mode_title", "选择发布方式", "Choose publish source"},
    {"c.prompt.publish_mode_upload", "使用已有上传", "Use an existing upload"},
    {"c.prompt.publish_mode_preview", "使用已有预览", "Use an existing preview"},
    {"c.prompt.publish_mode_app", "选择扫描到的应用", "Choose a scanned app"},
    {"c.prompt.publish_mode_files", "上传 APK 文件", "Upload APK files"},
    {"c.prompt.cancel", "取消", "Cancel"},
    {"c.prompt.choose_upload_title", "选择上传", "Choose an upload"},
    {"c.prompt.choose_upload_apps_title", "选择要预览的应用（空格多选）", "Choose apps to preview (space to multi-select)"},
    {"c.prompt.choose_preview_title", "选择预览", "Choose a preview"},
    {"c.prompt.choose_job_title", "选择任务", "Choose a job"},
    {"c.prompt.choose_app_title", "选择应用", "Choose an app"},
    {"c.prompt.choose_metadata_action", "metadata 操作", "Metadata action"},
    {"c.prompt.metadata_show", "查看 metadata", "Show metadata"},
    {"c.prompt.metadata_edit", "编辑 metadata", "Edit metadata"},
    {"c.prompt.metadata_upload", "上传 metadata YAML", "Upload metadata YAML"},
    {"c.prompt.metadata_appid", "appid", "appid"},
    {"c.prompt.metadata_file", "YAML 文件路径", "YAML file path"},
    {"c.prompt.metadata_field", "{}（留空保持不变）", "{} (empty keeps current)"},
    {"c.prompt.metadata_categories", "Categories（逗号分隔，留空保持不变）",
     "Categories (comma separated, empty keeps current)"},
    {"c.prompt.menu", "请输入选择编号", "Enter selection"},

    {"c.confirm.ack_prompt", "预览包含警告，确认继续？[y/N] ",
     "Preview has warnings; continue? [y/N] "},
    {"c.confirm.replace_prompt", "同版本覆盖：请输入 {} 确认: ",
     "Same-version replacement: type {} to confirm: "},
    {"c.confirm.publish_prompt", "确认发布 {}？[y/N] ", "Publish {}? [y/N] "},

    {"c.notify.publish_failed", "发布失败", "Publish failed"},
    {"c.notify.publish_complete", "发布完成", "Publish complete"},
    {"c.notify.publish_complete_body", "{} 已发布", "{} published"},
    {"c.notify.metadata_saved", "metadata 已保存", "Metadata saved"},

    {"c.menu.title", "fdroid-repo-client 菜单", "fdroid-repo-client menu"},
    {"c.menu.upload", "上传 APK", "Upload APKs"},
    {"c.menu.uploads", "查看上传列表", "List uploads"},
    {"c.menu.upload_show", "查看上传详情", "Show upload"},
    {"c.menu.preview", "创建预览", "Create preview"},
    {"c.menu.publish", "预览并发布", "Preview and publish"},
    {"c.menu.jobs", "查看任务", "View job"},
    {"c.menu.apps", "查看扫描到的应用", "List scanned apps"},
    {"c.menu.app", "查看应用详情", "Show app"},
    {"c.menu.metadata", "编辑/上传 metadata", "Edit/upload metadata"},
    {"c.menu.repos", "查看仓库", "List repos"},
    {"c.menu.info", "服务信息", "Service info"},
    {"c.menu.quit", "退出", "Quit"},

    {"c.label.extracting", "解析中", "extracting"},
    {"c.label.uploaded", "已上传", "uploaded"},
    {"c.label.scanning", "扫描中", "scanning"},
    {"c.label.ready", "就绪", "ready"},
    {"c.label.failed", "失败", "failed"},
    {"c.label.published", "已发布", "published"},
    {"c.label.queued", "排队中", "queued"},
    {"c.label.running", "运行中", "running"},
    {"c.label.done", "完成", "done"},
    {"c.label.upload", "上传", "upload"},
    {"c.label.publish", "发布", "publish"},
    {"c.label.metadata", "metadata", "metadata"},
    {"c.label.rescan", "重扫", "rescan"},
    {"c.label.new", "新增", "new"},
    {"c.label.upgrade", "升级", "upgrade"},
    {"c.label.downgrade", "降级", "downgrade"},
    {"c.label.same", "相同", "same"},
    {"c.label.ok", "正常", "ok"},
    {"c.label.warn", "警告", "warn"},
    {"c.label.block", "阻塞", "block"},

    {"c.info.api_version", "API 版本: {}", "API version: {}"},
    {"c.info.features", "功能: {}", "Features: {}"},
    {"c.info.max_upload", "最大上传: {}", "Max upload: {}"},
    {"c.info.max_json", "最大 JSON 请求: {}", "Max JSON body: {}"},
    {"c.info.max_files", "最大文件数: {}", "Max files: {}"},
    {"c.info.repo", "当前仓库: {} ({})", "Active repo: {} ({})"},

    {"c.repos.title", "仓库:", "Repositories:"},
    {"c.repos.none", "没有配置仓库。", "No repositories configured."},
    {"c.repos.error", "错误: {}", "error: {}"},
    {"c.repos.published", "已发布应用: {}", "published apps: {}"},
    {"c.repos.index_ok", "索引正常", "index ok"},
    {"c.repos.index_bad", "索引不可用", "index unavailable"},

    {"c.preview.none", "没有预览。", "No previews."},
    {"c.jobs.none", "没有任务。", "No jobs."},

    {"c.apps.title", "扫描到的应用:", "Scanned apps:"},
    {"c.apps.none", "没有扫描到应用。", "No apps found."},
    {"c.apps.header", "状态", "Status"},
    {"c.apps.name", "名称", "Name"},
    {"c.apps.version", "版本", "Version"},
    {"c.apps.meta", "metadata", "metadata"},
    {"c.apps.apk", "APK", "APK"},
    {"c.apps.published", "已发布", "published"},
    {"c.app.title", "应用 {}", "App {}"},
    {"c.app.name", "名称: {}", "Name: {}"},
    {"c.app.status", "状态: {}", "Status: {}"},
    {"c.app.metadata", "metadata: {}（{}）", "metadata: {} ({})"},
    {"c.app.metadata_error", "metadata 错误: {}", "metadata error: {}"},
    {"c.app.apks", "APK:", "APKs:"},
    {"c.app.published", "已发布版本:", "Published versions:"},
    {"c.app.metadata_fields", "Metadata:", "Metadata:"},
    {"c.app.id", "package: {}", "package: {}"},
    {"c.app.version_code", "versionCode: {}", "versionCode: {}"},
    {"c.app.version_name", "versionName: {}", "versionName: {}"},
    {"c.app.signer", "签名: {}", "signer: {}"},
    {"c.app.size", "大小: {}", "size: {}"},
    {"c.app.missing", "未设置", "(not set)"},

    {"c.uploads.title", "上传:", "Uploads:"},
    {"c.uploads.none", "没有上传。", "No uploads."},
    {"c.uploads.id", "ID", "ID"},
    {"c.uploads.created", "创建时间", "Created"},
    {"c.uploads.status", "状态", "Status"},
    {"c.uploads.files", "文件", "Files"},
    {"c.uploads.apks", "APK", "APKs"},
    {"c.uploads.size", "大小", "Size"},
    {"c.uploads.error_line", "    ! {}", "    ! {}"},
    {"c.upload.title", "上传 {}", "Upload {}"},
    {"c.upload.created", "创建时间: {}", "Created: {}"},
    {"c.upload.status", "状态: {}", "Status: {}"},
    {"c.upload.error", "错误: {}", "Error: {}"},
    {"c.upload.bytes", "大小: {}（{} 字节）", "Size: {} ({} bytes)"},
    {"c.upload.files", "解析文件:", "Files:"},
    {"c.upload.file_line", "  {}  {}  {}", "  {}  {}  {}"},
    {"c.upload.apks", "可用 APK:", "Usable APKs:"},
    {"c.upload.apk_line", "  {}  {} ({})  {}", "  {}  {} ({})  {}"},

    {"c.preview.title", "预览 {}", "Preview {}"},
    {"c.preview.upload", "上传: {}", "Upload: {}"},
    {"c.preview.app", "应用: {}", "App: {}"},
    {"c.preview.created", "创建时间: {}", "Created: {}"},
    {"c.preview.expires", "过期时间: {}", "Expires: {}"},
    {"c.preview.status", "状态: {}", "Status: {}"},
    {"c.preview.status_blocked", "阻塞", "BLOCKED"},
    {"c.preview.status_ready", "就绪", "ready"},
    {"c.preview.needs_ack", "（需确认警告）", " (warnings need ack)"},
    {"c.preview.replace", "（同版本覆盖）", " (same-version replacement)"},
    {"c.preview.replace_disabled", "同版本覆盖未启用（allow_replace=false）",
     "same-version replacement is disabled (allow_replace=false)"},
    {"c.preview.warnings", "警告:", "Warnings:"},
    {"c.preview.suggestion", "修复建议: {}", "Suggestion: {}"},
    {"c.preview.checks", "检查: {} 正常, {} 警告, {} 阻塞",
     "Checks: {} ok, {} warning(s), {} blocking"},
    {"c.preview.preflight", "预检:", "Preflight:"},
    {"c.preview.diff", "差异: +{} ~{} -{} ={}", "Diff: +{} ~{} -{} ={}"},
    {"c.preview.no_visible_changes", "  （没有可见变更）", "  (no visible changes)"},
    {"c.preview.commands", "将执行的命令:", "Commands:"},
    {"c.preview.copies", "APK 复制:", "APK copies:"},
    {"c.preview.create_metadata", "将生成 metadata:", "Metadata to create:"},
    {"c.preview.icons", "图标提取:", "Icons:"},
    {"c.preview.signs_unsigned", "将签名 {} 个未签名 APK", "Will sign {} unsigned APK(s)"},
    {"c.preview.plan_error", "计划错误: {}", "Plan error: {}"},
    {"c.preview.confirm", "覆盖确认文本: {}", "Replacement confirmation text: {}"},
    {"c.preview.apks", "APK:", "APKs:"},
    {"c.preview.verify", "校验:", "Verify:"},

    {"c.job.title", "任务 {}", "Job {}"},
    {"c.job.kind", "类型: {}", "Kind: {}"},
    {"c.job.state", "状态: {}", "State: {}"},
    {"c.job.progress", "进度: {}%", "Progress: {}%"},
    {"c.job.created", "创建时间: {}", "Created: {}"},
    {"c.job.error", "错误: {}", "Error: {}"},
    {"c.job.result", "结果: {}", "Result: {}"},
    {"c.job.upload", "上传: {}", "Upload: {}"},
    {"c.job.rolled_back", "已回滚", "rolled back"},
    {"c.job.ok", "成功: {}", "ok: {}"},
    {"c.job.log", "日志:", "Log:"},
    {"c.job.verify", "校验问题:", "Verification issues:"},

    {"c.tree.index", "index {}", "index {}"},
    {"c.tree.files_changed", "{}/{} 个文件变更", "{}/{} file(s) changed"},

    {"c.metadata.title", "metadata {}", "Metadata {}"},
    {"c.metadata.exists", "存在: {}", "exists: {}"},
    {"c.metadata.ok", "正常: {}", "ok: {}"},
    {"c.metadata.error", "错误: {}", "error: {}"},
    {"c.metadata.field", "{}: {}", "{}: {}"},
    {"c.metadata.builds", "Builds:", "Builds:"},
    {"c.metadata.build_line", "  versionCode={} versionName={}", "  versionCode={} versionName={}"},
    {"c.metadata.saved", "已保存 metadata: {}", "Saved metadata: {}"},

    {"c.help.main",
     "用法:\n"
     "  fdroid-repo-client [全局选项] <命令> [参数...]\n"
     "  fdroid-repo-client [全局选项] menu\n\n"
     "命令:\n"
     "  info                         服务版本、功能和限制\n"
     "  repos                        列出配置的仓库\n"
     "  apps                         列出扫描到的应用\n"
     "  app [appid]                  应用详情\n"
     "  upload <file.apk>...         上传 APK 并等待解析\n"
     "  uploads                      列出上传\n"
     "  upload-show [id]             上传详情\n"
     "  preview [upload-id|--app id] 创建预览（show <id> 查看预览）\n"
     "  publish [选项] [file.apk]... 预览、确认并发布\n"
     "  job [id] [--follow]          查看异步任务\n"
     "  metadata show|edit|upload    查看、编辑或上传 metadata\n"
     "  menu                         交互菜单\n\n"
     "全局选项:\n"
     "  -s, --server <url>     服务端地址（http:// 或 unix:）\n"
     "  -c, --config <path>    客户端配置文件\n"
     "      --lang <code>      输出语言: zh-CN|en-US|auto\n"
     "      --json             在 stdout 输出单个 JSON 文档（错误写入 stderr）\n"
     "      --no-notify        禁用桌面通知\n"
     "  -q, --quiet            不输出上传/任务进度和流式日志\n"
     "      --non-interactive  脚本模式（别名 --script）：隐含 --json、禁用提示\n"
     "      --show-unchanged   显示预览变更树中的未变更项\n"
     "  -V, --version          显示版本\n"
     "  -h, --help             显示帮助；也可用 help <command>\n",
     "Usage:\n"
     "  fdroid-repo-client [global options] <command> [args...]\n"
     "  fdroid-repo-client [global options] menu\n\n"
     "Commands:\n"
     "  info                         Service version, features and limits\n"
     "  repos                        List configured repositories\n"
     "  apps                         List scanned apps\n"
     "  app [appid]                  App details\n"
     "  upload <file.apk>...         Upload APKs and wait for scanning\n"
     "  uploads                      List uploads\n"
     "  upload-show [id]             Upload details\n"
     "  preview [upload-id|--app id] Create preview (use 'show <id>' to view)\n"
     "  publish [options] [file.apk]... Preview, confirm and publish\n"
     "  job [id] [--follow]          Show an async job\n"
     "  metadata show|edit|upload    Show, edit or upload metadata\n"
     "  menu                         Interactive menu\n\n"
     "Global options:\n"
     "  -s, --server <url>     Server address (http:// or unix:)\n"
     "  -c, --config <path>    Client config file\n"
     "      --lang <code>      Output language: zh-CN|en-US|auto\n"
     "      --json             Emit one JSON document on stdout (errors on stderr)\n"
     "      --no-notify        Disable desktop notifications\n"
     "  -q, --quiet            Suppress progress and streamed job logs\n"
     "      --non-interactive  Script mode (alias --script): implies --json, no prompts\n"
     "      --show-unchanged   Show unchanged entries in the preview tree\n"
     "  -V, --version          Show version\n"
     "  -h, --help             Show help; also 'help <command>'\n"},
    {"c.help.info", "用法: fdroid-repo-client info\n\n显示服务端版本、API 版本、功能、限制和当前仓库。\n",
     "Usage: fdroid-repo-client info\n\nShows server version, API version, features, limits and active repo.\n"},
    {"c.help.repos", "用法: fdroid-repo-client repos\n\n列出已配置的仓库和索引状态。\n",
     "Usage: fdroid-repo-client repos\n\nLists configured repositories and index status.\n"},
    {"c.help.apps", "用法: fdroid-repo-client apps\n\n列出 artifacts 目录中扫描到的应用。\n",
     "Usage: fdroid-repo-client apps\n\nLists apps scanned from the artifacts directory.\n"},
    {"c.help.app", "用法: fdroid-repo-client app [appid]\n\n显示应用 APK、metadata 和已发布版本。\n",
     "Usage: fdroid-repo-client app [appid]\n\nShows app APKs, metadata and published versions.\n"},
    {"c.help.upload",
     "用法: fdroid-repo-client upload <file.apk>...\n\n"
     "上传 APK（multipart 字段 files），等待后台解析并显示结果。\n",
     "Usage: fdroid-repo-client upload <file.apk>...\n\n"
     "Uploads APKs (multipart field 'files'), waits for background scanning and shows the result.\n"},
    {"c.help.uploads", "用法: fdroid-repo-client uploads\n\n列出当前会话的上传。\n",
     "Usage: fdroid-repo-client uploads\n\nLists uploads from the current server session.\n"},
    {"c.help.upload_show", "用法: fdroid-repo-client upload-show [upload-id]\n\n显示上传详情；省略 ID 时交互选择。\n",
     "Usage: fdroid-repo-client upload-show [upload-id]\n\nShows upload details; selects interactively if the id is omitted.\n"},
    {"c.help.preview",
     "用法:\n"
     "  fdroid-repo-client preview [upload-id] [--app <appid> | --appids a,b]\n"
     "  fdroid-repo-client preview --app <appid> [--version-code N]\n"
     "  fdroid-repo-client preview show [preview-id]\n\n"
     "创建或查看发布预览。预览 1 小时内有效且只能发布一次。\n",
     "Usage:\n"
     "  fdroid-repo-client preview [upload-id] [--app <appid> | --appids a,b]\n"
     "  fdroid-repo-client preview --app <appid> [--version-code N]\n"
     "  fdroid-repo-client preview show [preview-id]\n\n"
     "Create or view a release preview. Previews expire after one hour and can be published once.\n"},
    {"c.help.publish",
     "用法:\n"
     "  fdroid-repo-client publish [--ack] [--typed <text>] [--yes] [--dry-run] <file.apk>...\n"
     "  fdroid-repo-client publish --upload <upload-id> [options]\n"
     "  fdroid-repo-client publish --preview <preview-id> [options]\n"
     "  fdroid-repo-client publish --app <appid> [options]\n\n"
     "创建预览并在确认后发布。--dry-run 只创建并显示预览。\n"
     "阻塞的预览以退出码 1 结束；警告需 --ack；同版本覆盖需 --typed 与\n"
     "预览的 confirm_text（仓库名）一致；最终发布需 --yes（交互终端可确认）。\n",
     "Usage:\n"
     "  fdroid-repo-client publish [--ack] [--typed <text>] [--yes] [--dry-run] <file.apk>...\n"
     "  fdroid-repo-client publish --upload <upload-id> [options]\n"
     "  fdroid-repo-client publish --preview <preview-id> [options]\n"
     "  fdroid-repo-client publish --app <appid> [options]\n\n"
     "Creates a preview and publishes after confirmation. --dry-run only creates and shows the preview.\n"
     "A blocked preview exits with 1; warnings need --ack; same-version replacement needs --typed\n"
     "matching the preview confirm_text (repository name); final publishing needs --yes\n"
     "(or interactive confirmation).\n"},
    {"c.help.job", "用法: fdroid-repo-client job [job-id] [--follow]\n\n查看任务状态和日志；--follow 轮询直到完成。\n",
     "Usage: fdroid-repo-client job [job-id] [--follow]\n\nShows job state and log; --follow polls until completion.\n"},
    {"c.help.metadata",
     "用法:\n"
     "  fdroid-repo-client metadata show <appid>\n"
     "  fdroid-repo-client metadata edit <appid> [--name V] [--summary V] [--description V]\n"
     "      [--license V] [--categories a,b] [--source-code URL] [--issue-tracker URL]\n"
     "      [--website URL] [--author-name V] [--version-code N] [--version-name V]\n"
     "  fdroid-repo-client metadata upload <appid> <file.yml>\n\n"
     "查看、编辑或上传 metadata/<appid>.yml。编辑会保留未编辑字段；上传会先校验\nYAML 顶层为 mapping 再原子替换。\n",
     "Usage:\n"
     "  fdroid-repo-client metadata show <appid>\n"
     "  fdroid-repo-client metadata edit <appid> [--name V] [--summary V] [--description V]\n"
     "      [--license V] [--categories a,b] [--source-code URL] [--issue-tracker URL]\n"
     "      [--website URL] [--author-name V] [--version-code N] [--version-name V]\n"
     "  fdroid-repo-client metadata upload <appid> <file.yml>\n\n"
     "Show, edit or upload metadata/<appid>.yml. Editing preserves untouched fields;\n"
     "upload validates that the YAML top level is a mapping before atomic replacement.\n"},
};

const Ent* find_ent(std::string_view key) {
  for (const auto& e : kTable) {
    if (key == e.key) return &e;
  }
  return nullptr;
}

}  // namespace

std::string ctr_lang(std::string_view key, bool zh) {
  const Ent* e = find_ent(key);
  if (!e) return std::string(key);
  return zh ? e->zh : e->en;
}

std::string ctr(std::string_view key) {
  return ctr_lang(key, frt::current_language() == frt::Lang::Zh);
}

std::string ctr_args(std::string_view key, const std::vector<std::string>& args) {
  std::string s = ctr(key);
  std::size_t pos = 0;
  for (const auto& a : args) {
    pos = s.find("{}", pos);
    if (pos == std::string::npos) break;
    s.replace(pos, 2, a);
    pos += a.size();
  }
  return s;
}

}  // namespace frt::client
