#include "i18n.hpp"

#include <algorithm>
#include <cstdlib>
#include <map>

namespace frt {
namespace {

struct Entry {
  const char* key;
  const char* en;
  const char* zh;
};

// Keep this table flat and sorted; tr() falls back to the English string when a
// translation is missing so a new key never crashes the UI.
const Entry kEntries[] = {
    {"app.title", "F-Droid Repository Tool", "F-Droid 仓库发布工具"},
    {"common.cancel", "Cancel", "取消"},
    {"common.confirm", "Confirm", "确认"},
    {"common.no", "No", "否"},
    {"common.yes", "Yes", "是"},
    {"common.unknown", "unknown", "未知"},
    {"common.line", "line {}", "第 {} 行"},
    {"common.none", "none", "无"},
    {"common.all", "all", "全部"},
    {"common.total", "total", "合计"},
    {"common.items", "{} item(s)", "{} 项"},
    {"common.error", "error", "错误"},
    {"common.warning", "warning", "警告"},
    {"common.ok", "OK", "正常"},
    {"common.loading", "Loading…", "加载中…"},
    {"common.ready", "Ready", "就绪"},
    {"common.running", "Running…", "运行中…"},
    {"common.failed", "Failed", "失败"},
    {"common.done", "Done", "完成"},
    {"common.exit", "Quit", "退出"},
    {"common.back", "Back", "返回"},
    {"common.continue", "Press any key to continue", "按任意键继续"},
    {"common.seconds", "{}s", "{} 秒"},

    {"field.base", "repo base directory", "仓库工作目录"},
    {"field.name", "repo name", "仓库名称"},
    {"field.config", "config.yml", "config.yml"},
    {"field.metadata", "metadata directory", "metadata 目录"},
    {"field.repo_dir", "repo directory", "repo 目录"},
    {"field.artifacts", "APK directory", "APK 目录"},

    {"err.cannot_write", "cannot write {}: {}", "无法写入 {}：{}"},
    {"err.mkdir", "cannot create {}: {}", "无法创建 {}：{}"},
    {"err.not_writable", "{} is not writable", "{} 不可写"},
    {"err.lock_open", "cannot open lock {}: {}", "无法打开锁文件 {}：{}"},
    {"err.lock_busy", "another fdroid-repo-tool or fdroid process holds {}", "另一个 fdroid-repo-tool 或 fdroid 进程正占用 {}"},
    {"err.usage", "invalid arguments; run --help", "参数错误；请运行 --help"},
    {"err.no_config", "no config found; run init first", "未找到配置；请先运行 init"},
    {"err.bad_selection", "nothing selected", "未选择任何应用"},

    {"stage.nothing", "no APK selected", "未选择 APK"},
    {"stage.duplicate", "{} would overwrite {} from {}", "{} 会覆盖来自 {} 的 {}"},
    {"stage.missing", "APK not found: {}", "找不到 APK：{}"},
    {"stage.mkdir_failed", "cannot create staging directory {}: {}", "无法创建暂存目录 {}：{}"},
    {"stage.copy_failed", "cannot copy {} to {}: {}", "无法复制 {} 到 {}：{}"},
    {"stage.size_mismatch", "copy of {} has the wrong size", "{} 的副本大小不正确"},

    {"sources.status.new", "new", "新增"},
    {"sources.status.upgrade", "update", "更新"},
    {"sources.status.downgrade", "downgrade", "降级"},
    {"sources.status.same", "same", "相同"},
    {"sources.title", "Sources", "来源"},
    {"sources.explicit", "explicit APK list", "指定 APK 列表"},
    {"sources.dir", "APK source: {}", "APK 来源：{}"},
    {"sources.empty", "No APK found in {}", "{} 中未找到 APK"},
    {"sources.scan_hint", "r rescan   space select   a all   n none", "r 重新扫描   space 选择   a 全选   n 全不选"},
    {"sources.repo", "Repository: {}", "仓库：{}"},
    {"sources.selected", "{} selected / {} apps", "已选 {} / {} 个应用"},
    {"sources.version", "versionCode {}", "versionCode {}"},
    {"sources.abis", "ABIs: {}", "ABI：{}"},
    {"sources.signer", "signer {}", "签名者 {}"},
    {"sources.no_signer", "unsigned", "未签名"},
    {"sources.meta_missing", "no metadata", "缺少 metadata"},
    {"sources.meta_ok", "metadata ok", "metadata 正常"},

    {"check.apk.unreadable", "{}: cannot read APK: {}", "{}：无法读取 APK：{}"},
    {"check.apk.id", "{}: missing package name or versionCode", "{}：缺少包名或 versionCode"},
    {"check.apk.appid", "{}: invalid package name ({})", "{}：包名不合法（{}）"},
    {"check.apk.id_ok", "{} versionCode {}", "{} versionCode {}"},
    {"check.apk.file_name", "{} should be named {}", "{} 应命名为 {}"},
    {"check.apk.incoming_duplicate", "{} {}: {} and {} have different content", "{} {}：{} 与 {} 内容不同"},
    {"check.apk.incoming_same", "{} {} appears more than once with identical content", "{} {} 重复出现且内容相同"},
    {"check.apk.will_sign", "{} is unsigned; fdroid publish will sign it", "{} 未签名；将由 fdroid publish 签名"},
    {"check.apk.unsigned", "{} is unsigned", "{} 未签名"},
    {"check.apk.signature", "{} has an invalid signature", "{} 签名校验失败"},
    {"check.apk.signature_ok", "{} signed by {}", "{} 已签名，签名者 {}"},
    {"check.apk.multi_signers", "{} has {} signers", "{} 有 {} 个签名者"},
    {"check.apk.v2_missing", "{} targets SDK {} but is not v2 signed", "{} 目标 SDK {} 但未使用 v2 签名"},
    {"check.apk.debuggable", "{} is {}", "{} 为 {}"},
    {"check.apk.version_name", "{} has no versionName", "{} 没有 versionName"},
    {"check.apk.target_sdk", "{} targets SDK {} (< 23)", "{} 目标 SDK {}（低于 23）"},
    {"check.apk.no_target_sdk", "{} does not declare targetSdkVersion", "{} 未声明 targetSdkVersion"},
    {"check.apk.sdk_order", "{} has minSdk {} above targetSdk {}", "{} 的 minSdk {} 高于 targetSdk {}"},
    {"check.apk.downgrade", "{}: versionCode {} is below published {}", "{}：versionCode {} 低于已发布的 {}"},
    {"check.apk.duplicate", "{} {}: same versionCode with different content ({} vs {})", "{} {}：同一 versionCode 内容不同（{} / {}）"},
    {"check.apk.signer_allowed", "{}: new signer {} is allowed by metadata", "{}：metadata 允许新签名者 {}"},
    {"check.apk.signer_mismatch", "{}: signer {} differs from published {}", "{}：签名者 {} 与已发布的 {} 不同"},
    {"check.apk.multi_version", "{} ships {} versions at once", "{} 一次发布 {} 个版本"},
    {"check.meta.create", "{}: metadata will be created", "{}：将创建 metadata"},
    {"check.meta.missing", "{}: metadata is missing", "{}：缺少 metadata"},
    {"check.meta.invalid", "{}: cannot parse metadata: {}", "{}：无法解析 metadata：{}"},
    {"check.meta.fields", "{}: missing {}", "{}：缺少 {}"},
    {"check.meta.fields_ok", "{}: metadata fields are complete", "{}：metadata 字段完整"},
    {"check.meta.build_disabled", "{} {}: Builds entry is disabled", "{} {}：Builds 条目已禁用"},
    {"check.meta.build_missing_sign", "{} {}: unsigned APK needs a matching Builds entry", "{} {}：未签名 APK 需要匹配的 Builds 条目"},
    {"check.meta.build_missing", "{} {}: no matching Builds entry", "{} {}：没有匹配的 Builds 条目"},
    {"check.meta.build_version_name", "{} {}: metadata versionName {} differs from APK {}", "{} {}：metadata versionName {} 与 APK 的 {} 不同"},
    {"check.repo.new", "{} {}: new app", "{} {}：新应用"},
    {"check.repo.newer", "{} {}: newer than published {}", "{} {}：比已发布的 {} 更新"},
    {"check.repo.same", "{} {}: already published, unchanged", "{} {}：已发布且未变化"},

    {"diff.title", "Index preview", "索引预览"},
    {"diff.summary", "{} added, {} modified, {} unchanged", "新增 {}，修改 {}，未变 {}"},
    {"diff.fold", "… {} unchanged item(s) folded", "… 已折叠 {} 项未变内容"},
    {"diff.index", "index: {}  {}", "索引：{}  {}"},
    {"diff.meta_ok", "existing metadata", "metadata 已存在"},
    {"diff.meta_create", "will be created", "将创建"},
    {"diff.meta_missing", "missing (publish blocked)", "缺失（阻止发布）"},
    {"diff.pkg_stats", "{}/{} files", "{}/{} 个文件"},
    {"diff.empty", "Nothing to publish", "没有可发布的内容"},
    {"diff.unchanged_hidden", "unchanged entries hidden (u toggles)", "未变内容已隐藏（u 切换）"},

    {"preflight.title", "Preflight", "发布前检查"},
    {"preflight.no_base", "repository base directory is not configured", "未配置仓库工作目录"},
    {"preflight.base_missing", "repository directory not found: {}", "找不到仓库目录：{}"},
    {"preflight.base_ok", "repository directory: {}", "仓库目录：{}"},
    {"preflight.tool_missing", "required command not found: {}", "缺少必需命令：{}"},
    {"preflight.tool_ok", "found {}", "已找到 {}"},
    {"preflight.pyyaml", "PyYAML is required to read metadata", "读取 metadata 需要 PyYAML"},
    {"preflight.pil_missing", "Pillow (python3-pil) is missing; launcher icons cannot be extracted automatically", "缺少 Pillow（python3-pil）；无法自动提取应用图标"},
    {"preflight.pil_ok", "Pillow {}", "Pillow {}"},
    {"preflight.config_error", "cannot read {}: {}", "无法读取 {}：{}"},
    {"preflight.config_ok", "fdroid config: {}", "fdroid 配置：{}"},
    {"preflight.config_path", "custom config path {} differs from {} (fdroid update reads config.yml in the repository directory)", "自定义配置路径 {} 与 {} 不同（fdroid update 读取仓库目录中的 config.yml）"},
    {"preflight.repo_url_missing", "repo_url is not set; clients cannot install", "未设置 repo_url；客户端无法安装"},
    {"preflight.repo_url_default", "repo_url is still the sample value: {}", "repo_url 仍是示例值：{}"},
    {"preflight.repo_url_bad", "repo_url must end with /repo: {}", "repo_url 必须以 /repo 结尾：{}"},
    {"preflight.repo_url_ok", "repo_url: {}", "repo_url：{}"},
    {"preflight.config_field", "config.yml has no {}", "config.yml 缺少 {}"},
    {"preflight.keyalias_missing", "config.yml has neither repo_keyalias nor repo_pubkey", "config.yml 未设置 repo_keyalias 或 repo_pubkey"},
    {"preflight.pubkey_mode", "repo_pubkey mode: the index is updated without a local signing key", "repo_pubkey 模式：更新索引时不会使用本地签名密钥"},
    {"preflight.keystorepass_missing", "keystorepass/FDROID_KEY_STORE_PASS is not set", "未设置 keystorepass/FDROID_KEY_STORE_PASS"},
    {"preflight.keystore_missing", "signing keystore not found: {}", "找不到签名密钥库：{}"},
    {"preflight.create_key_hint", "run `fdroid update --create-key` in {} to create the signing key", "在 {} 中运行 `fdroid update --create-key` 生成签名密钥"},
    {"preflight.keystore_ok", "keystore: {}", "密钥库：{}"},
    {"preflight.keystore_perm", "keystore {} is readable by group/others", "密钥库 {} 可被其他用户读取"},
    {"preflight.smartcard", "keystore=NONE: a smartcard must be connected", "keystore=NONE：需要连接智能卡"},
    {"preflight.dir_ok", "writable: {}", "可写：{}"},
    {"preflight.cache", "cannot write the backup directory: {}", "无法写入备份目录：{}"},
    {"preflight.cache_ok", "backup directory: {}", "备份目录：{}"},
    {"preflight.keystore_unreadable", "signing keystore is not readable: {}", "签名密钥库不可读：{}"},
    {"preflight.space", "only {} free, need about {}", "仅剩 {}，约需 {}"},
    {"preflight.space_ok", "free space: {}", "可用空间：{}"},
    {"preflight.not_dir", "{} exists but is not a directory", "{} 存在但不是目录"},
    {"preflight.dir_missing", "{} does not exist yet", "{} 尚不存在"},
    {"preflight.index_not_file", "{} exists but is not a file", "{} 存在但不是文件"},
    {"preflight.index_unreadable", "index is not readable: {}", "索引文件不可读：{}"},

    {"publish.nothing", "nothing to publish", "没有可发布的内容"},
    {"publish.unreadable", "{}: {}", "{}：{}"},
    {"publish.duplicate_target", "two APKs would be published as {}", "两个 APK 将发布为同一个文件 {}"},
    {"publish.unsigned_blocked", "{} is unsigned and policy unsigned_apk is not \"sign\"", "{} 未签名，且策略 unsigned_apk 不是 \"sign\""},
    {"publish.backup_failed", "cannot create backup directory {}", "无法创建备份目录 {}"},
    {"publish.copy_mismatch", "{} changed during copy (expected {}, got {})", "{} 在复制过程中发生变化（预期 {}，实际 {}）"},
    {"publish.command_failed", "command failed ({}): exit {}", "命令失败（{}）：退出码 {}"},
    {"publish.plan_title", "Publish plan", "发布计划"},
    {"publish.confirm", "Publish {} APK(s) to {}?", "将 {} 个 APK 发布到 {}？"},
    {"publish.confirm_replace", "This replaces an already published versionCode.", "这会替换已发布的同一 versionCode。"},
    {"publish.running", "Publishing…", "正在发布…"},
    {"publish.rolled_back", "Publish failed; index and APK files were rolled back.", "发布失败；索引与 APK 文件已回滚。"},
    {"publish.rollback_failed", "rollback was incomplete: {}", "回滚不完整：{}"},
    {"publish.done", "Publish finished.", "发布完成。"},
    {"publish.no_commands", "no command to run", "没有要执行的命令"},
    {"publish.locked", "repository is locked by another process", "仓库被其他进程锁定"},
    {"publish.replace_flag", "allow_replace is on: the same versionCode may be replaced", "allow_replace 已开启：允许替换同一 versionCode"},
    {"publish.signs_unsigned", "fdroid publish will sign {} APK(s)", "fdroid publish 将签名 {} 个 APK"},
    {"publish.meta_plan", "metadata {}: will create {}", "metadata {}：将创建 {}"},
    {"publish.icon_plan", "icon {}: {} -> {}", "图标 {}：{} -> {}"},
    {"publish.meta_created", "created metadata {}", "已创建 metadata {}"},
    {"publish.icon_extracted", "icon {}: extracted {} from {} ({}x{})", "图标 {}：已提取 {}（来自 {}，{}x{}）"},
    {"publish.icon_exists", "icon {}: {} already exists, kept", "图标 {}：{} 已存在，保留原文件"},
    {"publish.icon_failed", "icon {}: cannot extract launcher icon: {} (continuing without a generated icon)", "图标 {}：无法提取应用图标：{}（继续发布，不生成图标）"},

    {"verify.index_invalid", "cannot read {}: {}", "无法读取 {}：{}"},
    {"verify.index_missing", "index-v2.json was not generated", "未生成 index-v2.json"},
    {"verify.index_missing_path", "missing {}", "缺少 {}"},
    {"verify.index_empty", "index-v2.json is empty", "index-v2.json 为空"},
    {"verify.jar_missing", "index-v1.jar is missing (older clients need it)", "缺少 index-v1.jar（旧版客户端需要）"},
    {"verify.timestamp", "index timestamp {} did not advance (was {})", "索引时间戳 {} 未更新（之前 {}）"},
    {"verify.timestamp_ok", "index timestamp: {}", "索引时间戳：{}"},
    {"verify.app_missing", "{} is missing from the index", "索引中缺少 {}"},
    {"verify.version_missing", "{} {} is missing from the index", "索引中缺少 {} {}"},
    {"verify.file_missing", "{} {}: published file {} is missing", "{} {}：发布文件 {} 不存在"},
    {"verify.hash", "{}: index hash {} does not match file {}", "{}：索引哈希 {} 与文件 {} 不一致"},
    {"verify.size", "{}: index size {} does not match file size {}", "{}：索引大小 {} 与文件大小 {} 不一致"},
    {"verify.signer_missing", "{} {}: index has no signer", "{} {}：索引中没有签名者"},
    {"verify.signer_changed", "{}: index signer {} differs from APK signer {}", "{}：索引签名者 {} 与 APK 签名者 {} 不同"},
    {"verify.version_name", "{}: index versionName {} differs from APK {}", "{}：索引 versionName {} 与 APK 的 {} 不同"},
    {"verify.ok", "{} APK(s) verified against index-v2.json", "{} 个 APK 已通过 index-v2.json 校验"},
    {"verify.address_mismatch", "index address {} differs from repo_url {}", "索引地址 {} 与 repo_url {} 不一致"},
    {"verify.entry_missing", "entry.json is missing; index-v2 clients need it", "缺少 entry.json；index-v2 客户端需要它"},
    {"verify.entry_invalid", "cannot parse entry.json: {}", "无法解析 entry.json：{}"},
    {"verify.entry_index_missing", "entry.json does not reference an index", "entry.json 未引用索引"},
    {"verify.entry_index_file_missing", "entry.json references a missing index: {}", "entry.json 引用的索引不存在：{}"},
    {"verify.entry_index_hash", "entry.json index sha256 {} does not match {}", "entry.json 中的索引 sha256 {} 与 {} 不一致"},
    {"verify.entry_index_size", "entry.json index size {} does not match {}", "entry.json 中的索引大小 {} 与 {} 不一致"},
    {"verify.entry_jar_missing", "entry.jar is missing; clients cannot verify index-v2", "缺少 entry.jar；客户端无法校验 index-v2"},
    {"verify.entry_jar_invalid", "cannot read entry.jar: {}", "无法读取 entry.jar：{}"},
    {"verify.entry_jar_mismatch", "entry.jar entry.json does not match entry.json on disk", "entry.jar 中的 entry.json 与磁盘上的 entry.json 不一致"},
    {"verify.entry_jar_unsigned", "entry.jar is not signed", "entry.jar 未签名"},
    {"verify.diff_missing", "entry.json references a missing diff: {}", "entry.json 引用的差量不存在：{}"},
    {"verify.diff_hash", "diff {}: sha256 {} does not match {}", "差量 {}：sha256 {} 与 {} 不一致"},
    {"verify.icon_missing", "{}: published index has no icon", "{}：发布索引中没有图标"},
    {"verify.icon_file_missing", "{}: icon file {} is missing", "{}：图标文件 {} 不存在"},
    {"verify.icon_hash", "{}: icon {} sha256 {} does not match {}", "{}：图标 {} 的 sha256 {} 与 {} 不一致"},
    {"verify.entry_ok", "entry.json and entry.jar verified", "entry.json 与 entry.jar 校验通过"},
    {"config.repo_apps", "{} app(s) published", "已发布 {} 个应用"},
    {"ui.repo_unpublished", "not published yet", "尚未发布"},
    {"verify.title", "Verify", "发布校验"},

    {"config.need_repo", "at least one [[repo]] section is required", "至少需要一个 [[repo]] 配置"},
    {"config.need_field", "missing {}", "缺少 {}"},
    {"config.repo_duplicate", "duplicate repo name: {}", "仓库名称重复：{}"},
    {"config.title", "Configuration", "配置"},
    {"config.path", "config file: {}", "配置文件：{}"},
    {"config.none", "no config found", "未找到配置"},
    {"config.repos", "{} repository section(s)", "{} 个仓库配置"},
    {"config.saved", "configuration written to {}", "配置已写入 {}"},
    {"config.init_created", "created configuration {}", "已创建配置 {}"},
    {"config.exists", "configuration already exists: {} (use --yes to overwrite)", "配置已存在：{}（使用 --yes 覆盖）"},
    {"config.init_layout", "created {} and {}", "已创建 {} 与 {}"},
    {"config.init_key_hint", "next: run `fdroid update --create-key` in the repository to create the signing key", "下一步：在仓库目录运行 `fdroid update --create-key` 生成签名密钥"},
    {"config.invalid", "invalid configuration", "配置无效"},

    {"cli.usage",
     "Usage:\n"
     "  fdroid-repo-tool [ui] [--config FILE] [--repo NAME]\n"
     "  fdroid-repo-tool web [--config FILE] [--repo NAME] [--listen HOST:PORT]\n"
     "  fdroid-repo-tool scan [--config FILE] [--repo NAME] [--json]\n"
     "  fdroid-repo-tool check [--config FILE] [--repo NAME] [--apk FILE ...]\n"
     "  fdroid-repo-tool release [--config FILE] [--repo NAME] [--apk FILE ...]\n"
     "  fdroid-repo-tool verify [--config FILE] [--repo NAME]\n"
     "  fdroid-repo-tool list [--config FILE]\n"
     "  fdroid-repo-tool init [--config FILE] [--repo NAME --base DIR]\n"
     "  fdroid-repo-tool --version\n"
     "\n"
     "Options:\n"
     "  --config FILE   config TOML (default: ./fdroid-repo.toml, then XDG config)\n"
     "  --repo NAME     repository section to use\n"
     "  --base DIR      repository working directory (init)\n"
     "  --artifacts DIR override the APK directory\n"
     "  --apk FILE      add one APK; may be repeated\n"
     "  --all           publish every discovered app\n"
     "  --yes           do not ask for confirmation\n"
     "  --dry-run       validate and show the plan without publishing\n"
     "  --json          machine readable output where supported\n"
     "  --lang LANG     auto, en-US or zh-CN\n"
     "  --listen ADDR   web UI address (default 127.0.0.1:8080)\n"
     "  --help          show this help",
     "用法：\n"
     "  fdroid-repo-tool [ui] [--config FILE] [--repo NAME]\n"
     "  fdroid-repo-tool web [--config FILE] [--repo NAME] [--listen HOST:PORT]\n"
     "  fdroid-repo-tool scan [--config FILE] [--repo NAME] [--json]\n"
     "  fdroid-repo-tool check [--config FILE] [--repo NAME] [--apk FILE ...]\n"
     "  fdroid-repo-tool release [--config FILE] [--repo NAME] [--apk FILE ...]\n"
     "  fdroid-repo-tool verify [--config FILE] [--repo NAME]\n"
     "  fdroid-repo-tool list [--config FILE]\n"
     "  fdroid-repo-tool init [--config FILE] [--repo NAME --base DIR]\n"
     "  fdroid-repo-tool --version\n"
     "\n"
     "选项：\n"
     "  --config FILE   配置文件（默认 ./fdroid-repo.toml，其次 XDG 配置）\n"
     "  --repo NAME     使用指定仓库\n"
     "  --base DIR      仓库工作目录（init）\n"
     "  --artifacts DIR 覆盖 APK 目录\n"
     "  --apk FILE      添加一个 APK，可重复\n"
     "  --all           发布所有发现的 APK\n"
     "  --yes           不询问确认\n"
     "  --dry-run       只校验并显示计划，不发布\n"
     "  --json          机器可读输出\n"
     "  --lang LANG     auto、en-US 或 zh-CN\n"
     "  --listen ADDR   Web UI 监听地址（默认 127.0.0.1:8080）\n"
     "  --help          显示帮助"},

    {"cli.help_hint", "run with --help for usage", "使用 --help 查看用法"},
    {"cli.unknown_command", "unknown command: {}", "未知命令：{}"},
    {"cli.repo_not_found", "repository not found in config: {}", "配置中找不到仓库：{}"},
    {"cli.using_repo", "repository: {}", "仓库：{}"},
    {"cli.config_written", "wrote {}", "已写入 {}"},
    {"cli.no_artifacts", "no APK directory configured; use --artifacts", "未配置 APK 目录；请使用 --artifacts"},
    {"cli.no_apks", "no APK found", "未找到 APK"},
    {"cli.scanned", "found {} APK(s) in {} app(s)", "在 {} 个应用中找到 {} 个 APK"},
    {"cli.selected", "{} APK(s) selected", "已选择 {} 个 APK"},
    {"cli.issues", "{} blocking, {} warning(s), {} ok", "{} 个阻止项，{} 个警告，{} 个正常"},
    {"cli.blocked", "blocked by {} issue(s)", "被 {} 个问题阻止"},
    {"cli.preview", "index preview", "索引预览"},
    {"cli.plan", "publish plan", "发布计划"},
    {"cli.published", "published {} APK(s)", "已发布 {} 个 APK"},
    {"cli.verified", "verification passed", "校验通过"},
    {"cli.verify_failed", "verification reported {} blocking issue(s)", "校验发现 {} 个阻止项"},
    {"cli.dry_run", "dry run: nothing was published", "试运行：未发布任何内容"},
    {"cli.need_confirm", "use --yes to confirm a non-interactive publish", "非交互发布请使用 --yes 确认"},
    {"cli.aborted", "aborted", "已取消"},
    {"cli.ack_warn", "{} warning(s) require --yes in non-interactive mode", "{} 个警告在非交互模式下需要 --yes 确认"},
    {"cli.repo_line", "{}  {}  ({})", "{}  {}（{}）"},
    {"cli.no_repos", "no repositories configured", "未配置任何仓库"},

    {"web.actions", "Actions", "操作"},
    {"web.apk_error", "{}: {}", "{}：{}"},
    {"web.app", "App", "应用"},
    {"web.app_not_found", "app not found in the APK directory: {}", "APK 目录中找不到应用：{}"},
    {"web.artifacts", "APK directory", "APK 目录"},
    {"web.bad_appid", "invalid application id", "应用 ID 无效"},
    {"web.bad_request", "Bad request", "请求无效"},
    {"web.blocked_hint", "Blocking issues must be fixed before publishing.", "发布前必须解决阻止项。"},
    {"web.busy_body", "Another publish is already running. Wait for it to finish.", "已有发布任务在运行，请等待完成。"},
    {"web.busy_title", "Publish already running", "发布任务进行中"},
    {"web.categories_hint", "Separate categories with commas, e.g. Internet, Security.", "分类用逗号分隔，例如 Internet, Security。"},
    {"web.create", "Create metadata", "新建 metadata"},
    {"web.edit", "Edit metadata", "编辑 metadata"},
    {"web.field_author", "Author", "作者"},
    {"web.field_categories", "Categories", "分类"},
    {"web.field_description", "Description", "描述"},
    {"web.field_issue_tracker", "Issue tracker", "问题追踪"},
    {"web.field_license", "License", "许可证"},
    {"web.field_name", "Name", "名称"},
    {"web.field_source_code", "Source code", "源代码"},
    {"web.field_summary", "Summary", "简介"},
    {"web.field_website", "Website", "网站"},
    {"web.file", "File", "文件"},
    {"web.incoming", "APKs in the build directory", "构建目录中的 APK"},
    {"web.job_done", "Publish finished.", "发布完成。"},
    {"web.job_failed", "Publish failed.", "发布失败。"},
    {"web.job_running", "Publishing… this page refreshes automatically.", "正在发布…此页面会自动刷新。"},
    {"web.job_title", "Publish job", "发布任务"},
    {"web.job_unknown", "unknown publish job", "未知的发布任务"},
    {"web.latest", "Latest", "最新版本"},
    {"web.listening", "Listening on {} (repo: {} at {})", "正在监听 {}（仓库：{}，目录：{}）"},
    {"web.meta_no", "missing", "缺失"},
    {"web.meta_yes", "present", "已存在"},
    {"web.metadata", "Metadata", "Metadata"},
    {"web.nav_home", "Home", "主页"},
    {"web.nav_new", "New app", "新建应用"},
    {"web.new_hint", "Saving writes metadata/<appid>.yml and opens the publish preview.", "保存后会写入 metadata/<appid>.yml 并打开发布预览。"},
    {"web.new_title", "New app", "新建应用"},
    {"web.no_apks_for_app", "no APK found for {}", "找不到 {} 的 APK"},
    {"web.no_apks_title", "No usable APK", "没有可用的 APK"},
    {"web.no_incoming", "No APK found in the build directory.", "构建目录中没有 APK。"},
    {"web.no_published", "Nothing has been published yet.", "尚未发布任何应用。"},
    {"web.no_versions", "No matching APK in the build directory.", "构建目录中没有匹配的 APK。"},
    {"web.not_found_body", "The page or app does not exist.", "页面或应用不存在。"},
    {"web.not_found_title", "Not found", "未找到"},
    {"web.pending", "not published", "未发布"},
    {"web.pick_hint", "Pick an APK to create metadata for.", "选择一个 APK 来创建 metadata。"},
    {"web.preview", "Preview", "预览"},
    {"web.preview_title", "Publish preview", "发布预览"},
    {"web.publish_now", "Publish now", "立即发布"},
    {"web.published", "Published apps", "已发布应用"},
    {"web.published_badge", "published", "已发布"},
    {"web.repo", "Repository", "仓库"},
    {"web.rescan", "Rescan APKs", "重新扫描 APK"},
    {"web.save", "Save", "保存"},
    {"web.save_failed", "cannot save metadata: {}", "无法保存 metadata：{}"},
    {"web.save_rewrite_hint", "Saving rewrites the YAML file; comments and key order are not preserved.", "保存会重写 YAML 文件，注释与字段顺序不会保留。"},
    {"web.saved", "Metadata saved.", "Metadata 已保存。"},
    {"web.sev_block", "ERROR", "错误"},
    {"web.sev_ok", "OK", "正常"},
    {"web.sev_warn", "WARN", "警告"},
    {"web.signer", "Signer", "签名者"},
    {"web.size", "Size", "大小"},
    {"web.status", "Status", "状态"},
    {"web.title", "F-Droid repository", "F-Droid 仓库"},
    {"web.version", "Version", "版本"},
    {"web.versions", "Versions", "版本数"},
    {"web.versions_incoming", "Versions in the build directory", "构建目录中的版本"},
    {"web.versions_published", "Published versions", "已发布版本"},

    {"ui.tab_sources", "Sources", "来源"},
    {"ui.tab_checks", "Checks", "检查"},
    {"ui.tab_preview", "Preview", "预览"},
    {"ui.tab_preflight", "Preflight", "预检"},
    {"ui.tab_publish", "Publish", "发布"},
    {"ui.tab_repo", "Repository", "仓库"},
    {"ui.quit", "q quit", "q 退出"},
    {"ui.tabs", "tab/1-6 switch", "tab/1-6 切换"},
    {"ui.select", "space select", "space 选择"},
    {"ui.reload", "r reload", "r 刷新"},
    {"ui.release", "enter release", "enter 发布"},
    {"ui.toggle_unchanged", "u unchanged", "u 未变项"},
    {"ui.detail", "d detail", "d 详情"},
    {"ui.scroll", "↑↓ scroll", "↑↓ 滚动"},
    {"ui.language", "l language", "l 语言"},
    {"ui.no_repo", "No repository configured", "未配置仓库"},
    {"ui.no_config", "No config found: {}", "未找到配置：{}"},
    {"ui.config_error", "Config error: {}", "配置错误：{}"},
    {"ui.repo", "repo", "仓库"},
    {"ui.apps", "apps", "应用"},
    {"ui.selected_count", "selected", "已选"},
    {"ui.issues_count", "issues", "问题"},
    {"ui.added", "added", "新增"},
    {"ui.modified", "modified", "修改"},
    {"ui.status", "status", "状态"},
    {"ui.log", "log", "日志"},
    {"ui.empty_log", "Publish output appears here.", "发布输出会显示在这里。"},
    {"ui.publish_start", "Publishing {} APK(s)…", "正在发布 {} 个 APK…"},
    {"ui.publish_done", "Publish completed. Check the log and verify.", "发布完成，请查看日志并校验。"},
    {"ui.publish_failed", "Publish failed: {}", "发布失败：{}"},
    {"ui.verify_running", "Verifying…", "正在校验…"},
    {"ui.verify_ok", "Verification passed.", "校验通过。"},
    {"ui.verify_failed", "Verification failed.", "校验失败。"},
    {"ui.confirm_title", "Confirm publish", "确认发布"},
    {"ui.confirm_body", "Publish {} APK(s) to {}?", "将 {} 个 APK 发布到 {}？"},
    {"ui.confirm_hint", "enter confirm   esc cancel", "enter 确认   esc 取消"},
    {"ui.need_fix", "Fix blocking issues before publishing.", "请先解决阻止项再发布。"},
    {"ui.need_fix_detail", "See the Checks/Preflight tabs for suggested fixes.", "修复建议见“检查”/“预检”标签。"},
    {"ui.repo_title", "Published apps", "已发布应用"},
    {"ui.repo_empty", "Repository has not been published yet.", "仓库尚未发布。"},
    {"ui.repo_versions", "{} version(s)", "{} 个版本"},
    {"ui.repo_latest", "latest {}", "最新 {}"},
    {"ui.no_selection", "Select at least one app in Sources.", "请在「来源」中至少选择一个应用。"},
    {"ui.scanning", "Scanning…", "正在扫描…"},
    {"ui.scan_done", "{} APK(s) in {} app(s)", "{} 个 APK，{} 个应用"},
    {"ui.error", "Error", "错误"},
    {"ui.hint_tab", "1-6 switch tabs", "1-6 切换标签"},

    {"issue.suggestion", "Suggestion: {}", "修复建议：{}"},
    {"hint.apk.unreadable",
     "Verify the APK is complete and readable with apksigner; make sure androguard is installed, then rebuild or re-download the file.",
     "用 apksigner 检查 APK 是否完整可读；确认已安装 androguard，然后重新构建或重新下载该文件。"},
    {"hint.apk.id",
     "Check that the APK has a valid package name and versionCode > 0, then rebuild it.",
     "确认 APK 具有合法包名且 versionCode > 0，然后重新打包。"},
    {"hint.apk.appid",
     "Android application ids may only contain letters, digits, '_' and '.'; fix the package id and rebuild.",
     "Android 包名只能包含字母、数字、下划线和点；修改 applicationId 后重新构建。"},
    {"hint.apk.file_name",
     "Rename the APK to <appid>_<versionCode>.apk, or relax [policy] file_name.",
     "把 APK 重命名为 <appid>_<versionCode>.apk，或在 [policy] 中调整 file_name。"},
    {"hint.apk.unsigned",
     "Sign the APK with apksigner, or set unsigned_apk = \"sign\" in [policy] (the metadata Builds entry must match the version).",
     "用 apksigner 签名 APK，或在 [policy] 中设置 unsigned_apk = \"sign\"（metadata 的 Builds 中需有对应版本的条目）。"},
    {"hint.apk.signature",
     "Re-sign the APK with a valid certificate using apksigner and check that the signature verifies.",
     "使用 apksigner 以有效证书重新签名 APK，并确认签名校验通过。"},
    {"hint.apk.duplicate",
     "Bump versionCode and rebuild; to replace a published version set allow_replace = true in [policy] and confirm with --typed <repo>; keep only one duplicate APK per batch.",
     "提升 versionCode 后重新构建；若要替换已发布版本，在 [policy] 设置 allow_replace = true 并用 --typed <仓库名> 确认；同一批中只保留一个重复 APK。"},
    {"hint.apk.downgrade",
     "Build with a versionCode higher than the latest published version, or adjust downgrade in [policy].",
     "使用高于已发布最新版本的 versionCode 重新构建，或在 [policy] 中调整 downgrade 策略。"},
    {"hint.apk.debuggable",
     "Use a release build without debuggable/testOnly flags and re-sign it.",
     "使用 release 构建（去掉 debuggable/testOnly 标记）并重新签名。"},
    {"hint.apk.signer_mismatch",
     "Sign with the same key as previous releases, or add the new certificate SHA-256 to AllowedAPKSigningKeys in metadata.",
     "使用与已发布版本相同的密钥签名，或在 metadata 的 AllowedAPKSigningKeys 中添加新证书的 SHA-256。"},
    {"hint.apk.target_sdk",
     "Raise targetSdkVersion to at least 23 with target >= minSdk, or adjust target_sdk in [policy].",
     "把 targetSdkVersion 提升到 23 及以上并确保不低于 minSdk，或在 [policy] 中调整 target_sdk。"},
    {"hint.meta.missing",
     "Create metadata/<appid>.yml (use New app in TUI/Web or the client metadata edit/upload commands), or enable create_metadata in [policy] to generate a skeleton.",
     "创建 metadata/<appid>.yml（可在 TUI/Web 新建，或用客户端 metadata edit/upload），或在 [policy] 中开启 create_metadata 自动生成骨架。"},
    {"hint.meta.invalid",
     "Fix metadata/<appid>.yml so it is valid YAML with a top-level mapping; Web edit or metadata upload rewrites it atomically.",
     "修复 metadata/<appid>.yml，使其为顶层 mapping 的合法 YAML；可用 Web 编辑或客户端 metadata upload 原子重写。"},
    {"hint.meta.fields",
     "Fill in Summary, Description, License and Categories in metadata/<appid>.yml, or adjust metadata_fields in [policy].",
     "在 metadata/<appid>.yml 中补全 Summary、Description、License、Categories，或在 [policy] 中调整 metadata_fields。"},
    {"hint.meta.build_disabled",
     "Remove disable: true for this versionCode from Builds in metadata/<appid>.yml.",
     "在 metadata/<appid>.yml 的 Builds 中删除该 versionCode 的 disable: true。"},
    {"hint.meta.build_missing",
     "Add a matching Builds entry for this versionCode in metadata/<appid>.yml, or adjust metadata_build in [policy].",
     "在 metadata/<appid>.yml 的 Builds 中添加该 versionCode 的匹配条目，或在 [policy] 中调整 metadata_build。"},
    {"hint.meta.build_missing_sign",
     "Add a Builds entry for this versionCode (with versionName/commit as needed) to metadata/<appid>.yml so fdroid publish can sign it.",
     "在 metadata/<appid>.yml 的 Builds 中添加该 versionCode 的条目（按需填写 versionName/commit），供 fdroid publish 签名。"},
    {"hint.preflight.base",
     "Set [[repo]].base to the existing, writable repository directory in the config file.",
     "在配置文件的 [[repo]] 中把 base 设置为已存在且可写的仓库目录。"},
    {"hint.preflight.tool",
     "Install the missing tools: sudo apt install fdroidserver apksigner default-jdk-headless python3 python3-yaml python3-pil androguard.",
     "安装缺失工具：sudo apt install fdroidserver apksigner default-jdk-headless python3 python3-yaml python3-pil androguard。"},
    {"hint.preflight.pyyaml",
     "Install PyYAML: sudo apt install python3-yaml (or pip install pyyaml).",
     "安装 PyYAML：sudo apt install python3-yaml（或 pip install pyyaml）。"},
    {"hint.preflight.config",
     "Check that <base>/config.yml exists and is valid YAML, or initialize the repository with fdroid init.",
     "检查 <base>/config.yml 是否存在且 YAML 合法，或运行 fdroid init 初始化仓库。"},
    {"hint.preflight.repo_url",
     "Set repo_url in config.yml to the full repository URL ending in /repo, e.g. https://example.org/fdroid/repo.",
     "把 config.yml 的 repo_url 设置为以 /repo 结尾的完整仓库 URL，例如 https://example.org/fdroid/repo。"},
    {"hint.preflight.keyalias",
     "Set repo_keyalias and keystore in config.yml, or configure repo_pubkey for a smartcard setup.",
     "在 config.yml 设置 repo_keyalias 和 keystore，或配置 repo_pubkey（智能卡模式）。"},
    {"hint.preflight.keystorepass",
     "Set keystorepass/keypass in config.yml or export FDROID_KEY_STORE_PASS.",
     "在 config.yml 的 keystorepass/keypass 中设置密码，或导出 FDROID_KEY_STORE_PASS。"},
    {"hint.preflight.keystore",
     "Fix the keystore path/permissions in config.yml, or generate a key with fdroid update --create-key.",
     "修正 config.yml 中的 keystore 路径/权限，或运行 fdroid update --create-key 生成密钥库。"},
    {"hint.preflight.cache",
     "Make the cache directory writable (default ~/.cache/fdroid-repo-tool or FRT_CACHE); under systemd set XDG_CACHE_HOME appropriately.",
     "确保缓存目录可写（默认 ~/.cache/fdroid-repo-tool 或 FRT_CACHE）；systemd 下正确设置 XDG_CACHE_HOME。"},
    {"hint.preflight.space",
     "Free disk space: keep at least 1.5x the APK size plus 8 MiB available.",
     "清理磁盘空间：至少保留 APK 大小 1.5 倍加 8 MiB 的可用空间。"},
    {"hint.preflight.index",
     "Fix the [[repo]].index path or restore index-v2.json; make sure it is a readable regular file.",
     "修正 [[repo]].index 路径或恢复 index-v2.json，确保它是可读的普通文件。"},
    {"hint.verify.index",
     "Re-run fdroid update / release, or restore index-v2.json from backup if the index is corrupt.",
     "重新运行 fdroid update 或 release；若索引损坏，从备份恢复 index-v2.json。"},
    {"hint.verify.entry",
     "Re-run fdroid update to regenerate entry.json/entry.jar with a valid signature, or restore them from backup.",
     "重新运行 fdroid update 生成并签名 entry.json/entry.jar，或从备份恢复。"},
    {"hint.verify.diff",
     "Re-run fdroid update to regenerate the diff files, or remove stale diff references from entry.json.",
     "重新运行 fdroid update 生成 diff 文件，或清理 entry.json 中过期的 diff 引用。"},
    {"hint.verify.app",
     "Publish the APK again and verify the index and repo files were not modified manually.",
     "重新发布该 APK，并确认索引和 repo 文件未被手工修改。"},
    {"hint.verify.file",
     "Restore the published APK into repo/ or re-publish; avoid deleting files referenced by the index.",
     "把已发布 APK 恢复到 repo/ 或重新发布；不要删除索引引用的文件。"},
    {"hint.verify.hash",
     "The APK on disk differs from the index: restore the original file or re-publish to regenerate the index.",
     "磁盘上的 APK 与索引不一致：恢复原文件或重新发布以重建索引。"},
    {"hint.verify.signer",
     "Re-publish with the original signing key, or update metadata/index through a proper release.",
     "使用原签名密钥重新发布，或通过正常发布流程更新 metadata/索引。"},
    {"hint.verify.icon",
     "Provide metadata/<appid>/en-US/icon.png (or jpg/jpeg) and re-publish, or check the repo icon files and hashes.",
     "提供 metadata/<appid>/en-US/icon.png（或 jpg/jpeg）后重新发布，或检查 repo 中的图标文件和哈希。"},
    {"hint.generic",
     "Fix the reported problem and re-run check/preflight; see the detail for the affected file.",
     "修复报告的问题后重新运行检查/预检；具体文件见详细信息。"},
};

const std::map<std::string, const Entry*>& table() {
  static const std::map<std::string, const Entry*> t = [] {
    std::map<std::string, const Entry*> m;
    for (const auto& e : kEntries) m.emplace(e.key, &e);
    return m;
  }();
  return t;
}

Lang g_lang = Lang::En;

std::string from_locale() {
  for (const char* name : {"LC_ALL", "LC_MESSAGES", "LANG"}) {
    if (const char* v = std::getenv(name); v && *v) {
      std::string s(v);
      std::transform(s.begin(), s.end(), s.begin(),
                     [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
      if (s.rfind("zh", 0) == 0) return "zh";
      if (s.rfind("en", 0) == 0) return "en";
    }
  }
  return "en";
}

}  // namespace

void set_language_setting(const std::string& setting) {
  std::string s = setting;
  std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
    return static_cast<char>(std::tolower(c));
  });
  if (s == "zh" || s.rfind("zh-", 0) == 0 || s.rfind("zh_", 0) == 0) {
    g_lang = Lang::Zh;
  } else if (s == "en" || s.rfind("en-", 0) == 0 || s.rfind("en_", 0) == 0) {
    g_lang = Lang::En;
  } else {
    g_lang = from_locale() == "zh" ? Lang::Zh : Lang::En;
  }
}

Lang current_language() { return g_lang; }
std::string language_code() { return g_lang == Lang::Zh ? "zh-CN" : "en-US"; }
const std::vector<std::string>& supported_languages() {
  static const std::vector<std::string> v = {"auto", "en-US", "zh-CN"};
  return v;
}

std::string tr(std::string_view key) {
  auto it = table().find(std::string(key));
  if (it == table().end()) return std::string(key);
  return g_lang == Lang::Zh ? it->second->zh : it->second->en;
}

std::string tr_args(std::string_view key, const std::vector<std::string>& args) {
  std::string s = tr(key);
  std::size_t pos = 0;
  for (const auto& a : args) {
    pos = s.find("{}", pos);
    if (pos == std::string::npos) break;
    s.replace(pos, 2, a);
    pos += a.size();
  }
  return s;
}

}  // namespace frt
