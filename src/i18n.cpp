#include "i18n.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#ifdef __linux__
#include <climits>
#include <unistd.h>
#endif

#ifndef FRT_PO_DIR
#define FRT_PO_DIR ""
#endif

#ifndef FRT_INSTALL_PO_DIR
#define FRT_INSTALL_PO_DIR ""
#endif

namespace frt {
namespace {

struct Entry {
  const char* key;
  const char* en;
};

// Source string table: stable message key -> English source text (msgid).
// Translations live in po/<lang>.po and are maintained through Weblate.
// After changing this table run: python3 scripts/i18n_extract.py --write-pot
const Entry kEntries[] = {
    {"app.title", "F-Droid Repository Tool"},
    {"common.cancel", "Cancel"},
    {"common.confirm", "Confirm"},
    {"common.no", "No"},
    {"common.yes", "Yes"},
    {"common.unknown", "unknown"},
    {"common.line", "line {}"},
    {"common.none", "none"},
    {"common.all", "all"},
    {"common.total", "total"},
    {"common.items", "{} item(s)"},
    {"common.error", "error"},
    {"common.warning", "warning"},
    {"common.ok", "OK"},
    {"common.loading", "Loading…"},
    {"common.ready", "Ready"},
    {"common.running", "Running…"},
    {"common.failed", "Failed"},
    {"common.done", "Done"},
    {"common.exit", "Quit"},
    {"common.back", "Back"},
    {"common.continue", "Press any key to continue"},
    {"common.seconds", "{}s"},
    {"field.base", "repo base directory"},
    {"field.name", "repo name"},
    {"field.config", "config.yml"},
    {"field.metadata", "metadata directory"},
    {"field.repo_dir", "repo directory"},
    {"field.artifacts", "APK directory"},
    {"err.cannot_write", "cannot write {}: {}"},
    {"err.mkdir", "cannot create {}: {}"},
    {"err.not_writable", "{} is not writable"},
    {"err.lock_open", "cannot open lock {}: {}"},
    {"err.lock_busy", "another fdroid-repo-tool or fdroid process holds {}"},
    {"err.usage", "invalid arguments; run --help"},
    {"err.no_config", "no config found; run init first"},
    {"err.bad_selection", "nothing selected"},
    {"stage.nothing", "no APK selected"},
    {"stage.duplicate", "{} would overwrite {} from {}"},
    {"stage.missing", "APK not found: {}"},
    {"stage.mkdir_failed", "cannot create staging directory {}: {}"},
    {"stage.copy_failed", "cannot copy {} to {}: {}"},
    {"stage.size_mismatch", "copy of {} has the wrong size"},
    {"sources.status.new", "new"},
    {"sources.status.upgrade", "update"},
    {"sources.status.downgrade", "downgrade"},
    {"sources.status.same", "same"},
    {"sources.title", "Sources"},
    {"sources.explicit", "explicit APK list"},
    {"sources.dir", "APK source: {}"},
    {"sources.empty", "No APK found in {}"},
    {"sources.scan_hint", "r rescan   space select   a all   n none"},
    {"sources.repo", "Repository: {}"},
    {"sources.selected", "{} selected / {} apps"},
    {"sources.version", "versionCode {}"},
    {"sources.abis", "ABIs: {}"},
    {"sources.signer", "signer {}"},
    {"sources.no_signer", "unsigned"},
    {"sources.meta_missing", "no metadata"},
    {"sources.meta_ok", "metadata ok"},
    {"check.apk.unreadable", "{}: cannot read APK: {}"},
    {"check.apk.id", "{}: missing package name or versionCode"},
    {"check.apk.appid", "{}: invalid package name ({})"},
    {"check.apk.id_ok", "{} versionCode {}"},
    {"check.apk.file_name", "{} should be named {}"},
    {"check.apk.incoming_duplicate", "{} {}: {} and {} have different content"},
    {"check.apk.incoming_same", "{} {} appears more than once with identical content"},
    {"check.apk.will_sign", "{} is unsigned; fdroid publish will sign it"},
    {"check.apk.unsigned", "{} is unsigned"},
    {"check.apk.signature", "{} has an invalid signature"},
    {"check.apk.signature_ok", "{} signed by {}"},
    {"check.apk.multi_signers", "{} has {} signers"},
    {"check.apk.v2_missing", "{} targets SDK {} but is not v2 signed"},
    {"check.apk.debuggable", "{} is {}"},
    {"check.apk.version_name", "{} has no versionName"},
    {"check.apk.target_sdk", "{} targets SDK {} (< 23)"},
    {"check.apk.no_target_sdk", "{} does not declare targetSdkVersion"},
    {"check.apk.sdk_order", "{} has minSdk {} above targetSdk {}"},
    {"check.apk.downgrade", "{}: versionCode {} is below published {}"},
    {"check.apk.duplicate", "{} {}: same versionCode with different content ({} vs {})"},
    {"check.apk.signer_allowed", "{}: new signer {} is allowed by metadata"},
    {"check.apk.signer_mismatch", "{}: signer {} differs from published {}"},
    {"check.apk.multi_version", "{} ships {} versions at once"},
    {"check.meta.create", "{}: metadata will be created"},
    {"check.meta.missing", "{}: metadata is missing"},
    {"check.meta.invalid", "{}: cannot parse metadata: {}"},
    {"check.meta.fields", "{}: missing {}"},
    {"check.meta.fields_ok", "{}: metadata fields are complete"},
    {"check.meta.build_disabled", "{} {}: Builds entry is disabled"},
    {"check.meta.build_missing_sign", "{} {}: unsigned APK needs a matching Builds entry"},
    {"check.meta.build_missing", "{} {}: no matching Builds entry"},
    {"check.meta.build_version_name", "{} {}: metadata versionName {} differs from APK {}"},
    {"check.repo.new", "{} {}: new app"},
    {"check.repo.newer", "{} {}: newer than published {}"},
    {"check.repo.same", "{} {}: already published, unchanged"},
    {"diff.title", "Index preview"},
    {"diff.summary", "{} added, {} modified, {} unchanged"},
    {"diff.fold", "… {} unchanged item(s) folded"},
    {"diff.index", "index: {}  {}"},
    {"diff.meta_ok", "existing metadata"},
    {"diff.meta_create", "will be created"},
    {"diff.meta_missing", "missing (publish blocked)"},
    {"diff.pkg_stats", "{}/{} files"},
    {"diff.empty", "Nothing to publish"},
    {"diff.unchanged_hidden", "unchanged entries hidden (u toggles)"},
    {"preflight.title", "Preflight"},
    {"preflight.no_base", "repository base directory is not configured"},
    {"preflight.base_missing", "repository directory not found: {}"},
    {"preflight.base_ok", "repository directory: {}"},
    {"preflight.tool_missing", "required command not found: {}"},
    {"preflight.tool_ok", "found {}"},
    {"preflight.pyyaml", "PyYAML is required to read metadata"},
    {"preflight.pil_missing", "Pillow (python3-pil) is missing; launcher icons cannot be extracted automatically"},
    {"preflight.pil_ok", "Pillow {}"},
    {"preflight.cairosvg_missing", "CairoSVG (python3-cairosvg) is missing; adaptive/vector launcher icons cannot be rendered"},
    {"preflight.cairosvg_ok", "CairoSVG {}"},
    {"preflight.config_error", "cannot read {}: {}"},
    {"preflight.config_ok", "fdroid config: {}"},
    {"preflight.config_path", "custom config path {} differs from {} (fdroid update reads config.yml in the repository directory)"},
    {"preflight.repo_url_missing", "repo_url is not set; clients cannot install"},
    {"preflight.repo_url_default", "repo_url is still the sample value: {}"},
    {"preflight.repo_url_bad", "repo_url must end with /repo: {}"},
    {"preflight.repo_url_ok", "repo_url: {}"},
    {"preflight.config_field", "config.yml has no {}"},
    {"preflight.keyalias_missing", "config.yml has neither repo_keyalias nor repo_pubkey"},
    {"preflight.pubkey_mode", "repo_pubkey mode: the index is updated without a local signing key"},
    {"preflight.keystorepass_missing", "keystorepass/FDROID_KEY_STORE_PASS is not set"},
    {"preflight.keystore_missing", "signing keystore not found: {}"},
    {"preflight.create_key_hint", "run `fdroid update --create-key` in {} to create the signing key"},
    {"preflight.keystore_ok", "keystore: {}"},
    {"preflight.keystore_perm", "keystore {} is readable by group/others"},
    {"preflight.smartcard", "keystore=NONE: a smartcard must be connected"},
    {"preflight.dir_ok", "writable: {}"},
    {"preflight.cache", "cannot write the backup directory: {}"},
    {"preflight.cache_ok", "backup directory: {}"},
    {"preflight.keystore_unreadable", "signing keystore is not readable: {}"},
    {"preflight.space", "only {} free, need about {}"},
    {"preflight.space_ok", "free space: {}"},
    {"preflight.not_dir", "{} exists but is not a directory"},
    {"preflight.dir_missing", "{} does not exist yet"},
    {"preflight.index_not_file", "{} exists but is not a file"},
    {"preflight.index_unreadable", "index is not readable: {}"},
    {"publish.nothing", "nothing to publish"},
    {"publish.unreadable", "{}: {}"},
    {"publish.duplicate_target", "two APKs would be published as {}"},
    {"publish.unsigned_blocked", "{} is unsigned and policy unsigned_apk is not \"sign\""},
    {"publish.backup_failed", "cannot create backup directory {}"},
    {"publish.copy_mismatch", "{} changed during copy (expected {}, got {})"},
    {"publish.command_failed", "command failed ({}): exit {}"},
    {"publish.plan_title", "Publish plan"},
    {"publish.confirm", "Publish {} APK(s) to {}?"},
    {"publish.confirm_replace", "This replaces an already published versionCode."},
    {"publish.running", "Publishing…"},
    {"publish.rolled_back", "Publish failed; index and APK files were rolled back."},
    {"publish.rollback_failed", "rollback was incomplete: {}"},
    {"publish.done", "Publish finished."},
    {"publish.no_commands", "no command to run"},
    {"publish.locked", "repository is locked by another process"},
    {"publish.replace_flag", "allow_replace is on: the same versionCode may be replaced"},
    {"publish.signs_unsigned", "fdroid publish will sign {} APK(s)"},
    {"publish.meta_plan", "metadata {}: will create {}"},
    {"publish.icon_plan", "icon {}: {} -> {}"},
    {"publish.meta_created", "created metadata {}"},
    {"publish.icon_extracted", "icon {}: extracted {} from {} ({}x{})"},
    {"publish.icon_updated", "icon {}: refreshed {} from {} ({}x{})"},
    {"publish.full_repo_note", "fdroid update rebuilds the entire repository index; the selected APKs are added before the full update."},
    {"publish.duplicate_removed", "removed duplicate repository APK {} (identical content)"},
    {"publish.icon_exists", "icon {}: {} already exists, kept"},
    {"publish.icon_failed", "icon {}: cannot extract launcher icon: {} (continuing without a generated icon)"},
    {"verify.index_invalid", "cannot read {}: {}"},
    {"verify.index_missing", "index-v2.json was not generated"},
    {"verify.index_missing_path", "missing {}"},
    {"verify.index_empty", "index-v2.json is empty"},
    {"verify.jar_missing", "index-v1.jar is missing (older clients need it)"},
    {"verify.timestamp", "index timestamp {} did not advance (was {})"},
    {"verify.timestamp_ok", "index timestamp: {}"},
    {"verify.app_missing", "{} is missing from the index"},
    {"verify.version_missing", "{} {} is missing from the index"},
    {"verify.file_missing", "{} {}: published file {} is missing"},
    {"verify.hash", "{}: index hash {} does not match file {}"},
    {"verify.size", "{}: index size {} does not match file size {}"},
    {"verify.signer_missing", "{} {}: index has no signer"},
    {"verify.signer_changed", "{}: index signer {} differs from APK signer {}"},
    {"verify.version_name", "{}: index versionName {} differs from APK {}"},
    {"verify.ok", "{} APK(s) verified against index-v2.json"},
    {"verify.address_mismatch", "index address {} differs from repo_url {}"},
    {"verify.entry_missing", "entry.json is missing; index-v2 clients need it"},
    {"verify.entry_invalid", "cannot parse entry.json: {}"},
    {"verify.entry_index_missing", "entry.json does not reference an index"},
    {"verify.entry_index_file_missing", "entry.json references a missing index: {}"},
    {"verify.entry_index_hash", "entry.json index sha256 {} does not match {}"},
    {"verify.entry_index_size", "entry.json index size {} does not match {}"},
    {"verify.entry_jar_missing", "entry.jar is missing; clients cannot verify index-v2"},
    {"verify.entry_jar_invalid", "cannot read entry.jar: {}"},
    {"verify.entry_jar_mismatch", "entry.jar entry.json does not match entry.json on disk"},
    {"verify.entry_jar_unsigned", "entry.jar is not signed"},
    {"verify.diff_missing", "entry.json references a missing diff: {}"},
    {"verify.diff_hash", "diff {}: sha256 {} does not match {}"},
    {"verify.icon_missing", "{}: published index has no icon"},
    {"verify.icon_file_missing", "{}: icon file {} is missing"},
    {"verify.icon_hash", "{}: icon {} sha256 {} does not match {}"},
    {"verify.entry_ok", "entry.json and entry.jar verified"},
    {"config.repo_apps", "{} app(s) published"},
    {"ui.repo_unpublished", "not published yet"},
    {"verify.title", "Verify"},
    {"config.need_repo", "at least one [[repo]] section is required"},
    {"config.need_field", "missing {}"},
    {"config.repo_duplicate", "duplicate repo name: {}"},
    {"config.title", "Configuration"},
    {"config.path", "config file: {}"},
    {"config.none", "no config found"},
    {"config.repos", "{} repository section(s)"},
    {"config.saved", "configuration written to {}"},
    {"config.init_created", "created configuration {}"},
    {"config.exists", "configuration already exists: {} (use --yes to overwrite)"},
    {"config.init_layout", "created {} and {}"},
    {"config.init_key_hint", "next: run `fdroid update --create-key` in the repository to create the signing key"},
    {"config.invalid", "invalid configuration"},
    {"cli.usage", "Usage:\n  fdroid-repo-tool [ui] [--config FILE] [--repo NAME]\n  fdroid-repo-tool web [--config FILE] [--repo NAME] [--listen HOST:PORT]\n  fdroid-repo-tool scan [--config FILE] [--repo NAME] [--json]\n  fdroid-repo-tool check [--config FILE] [--repo NAME] [--apk FILE ...]\n  fdroid-repo-tool release [--config FILE] [--repo NAME] [--apk FILE ...]\n  fdroid-repo-tool verify [--config FILE] [--repo NAME]\n  fdroid-repo-tool list [--config FILE]\n  fdroid-repo-tool init [--config FILE] [--repo NAME --base DIR]\n  fdroid-repo-tool --version\n\nOptions:\n  --config FILE   config TOML (default: ./fdroid-repo.toml, then XDG config)\n  --repo NAME     repository section to use\n  --base DIR      repository working directory (init)\n  --artifacts DIR override the APK directory\n  --apk FILE      add one APK; may be repeated\n  --all           publish every discovered app\n  --yes           do not ask for confirmation\n  --dry-run       validate and show the plan without publishing\n  --json          machine readable output where supported\n  --lang LANG     auto, en-US, zh-CN or any installed PO language\n  --listen ADDR   web UI address (default 127.0.0.1:8080)\n  --help          show this help"},
    {"cli.help_hint", "run with --help for usage"},
    {"cli.unknown_command", "unknown command: {}"},
    {"cli.repo_not_found", "repository not found in config: {}"},
    {"cli.using_repo", "repository: {}"},
    {"cli.config_written", "wrote {}"},
    {"cli.no_artifacts", "no APK directory configured; use --artifacts"},
    {"cli.no_apks", "no APK found"},
    {"cli.scanned", "found {} APK(s) in {} app(s)"},
    {"cli.selected", "{} APK(s) selected"},
    {"cli.issues", "{} blocking, {} warning(s), {} ok"},
    {"cli.blocked", "blocked by {} issue(s)"},
    {"cli.preview", "index preview"},
    {"cli.plan", "publish plan"},
    {"cli.published", "published {} APK(s)"},
    {"cli.verified", "verification passed"},
    {"cli.verify_failed", "verification reported {} blocking issue(s)"},
    {"cli.dry_run", "dry run: nothing was published"},
    {"cli.need_confirm", "use --yes to confirm a non-interactive publish"},
    {"cli.aborted", "aborted"},
    {"cli.ack_warn", "{} warning(s) require --yes in non-interactive mode"},
    {"cli.repo_line", "{}  {}  ({})"},
    {"cli.no_repos", "no repositories configured"},
    {"web.actions", "Actions"},
    {"web.apk_error", "{}: {}"},
    {"web.app", "App"},
    {"web.app_not_found", "app not found in the APK directory: {}"},
    {"web.artifacts", "APK directory"},
    {"web.bad_appid", "invalid application id"},
    {"web.bad_request", "Bad request"},
    {"web.blocked_hint", "Blocking issues must be fixed before publishing."},
    {"web.busy_body", "Another publish is already running. Wait for it to finish."},
    {"web.busy_title", "Publish already running"},
    {"web.categories_hint", "Separate categories with commas, e.g. Internet, Security."},
    {"web.create", "Create metadata"},
    {"web.edit", "Edit metadata"},
    {"web.field_author", "Author"},
    {"web.field_categories", "Categories"},
    {"web.field_description", "Description"},
    {"web.field_issue_tracker", "Issue tracker"},
    {"web.field_license", "License"},
    {"web.field_name", "Name"},
    {"web.field_source_code", "Source code"},
    {"web.field_summary", "Summary"},
    {"web.field_website", "Website"},
    {"web.file", "File"},
    {"web.incoming", "APKs in the build directory"},
    {"web.job_done", "Publish finished."},
    {"web.job_failed", "Publish failed."},
    {"web.job_running", "Publishing… the log updates live."},
    {"web.job_title", "Publish job"},
    {"web.job_unknown", "unknown publish job"},
    {"web.latest", "Latest"},
    {"web.listening", "Listening on {} (repo: {} at {})"},
    {"web.meta_no", "missing"},
    {"web.meta_yes", "present"},
    {"web.metadata", "Metadata"},
    {"web.nav_home", "Home"},
    {"web.nav_new", "New app"},
    {"web.new_hint", "Saving writes metadata/<appid>.yml and opens the publish preview."},
    {"web.new_title", "New app"},
    {"web.no_apks_for_app", "no APK found for {}"},
    {"web.no_apks_title", "No usable APK"},
    {"web.no_incoming", "No APK found in the build directory."},
    {"web.no_published", "Nothing has been published yet."},
    {"web.no_versions", "No matching APK in the build directory."},
    {"web.not_found_body", "The page or app does not exist."},
    {"web.not_found_title", "Not found"},
    {"web.pending", "not published"},
    {"web.pick_hint", "Pick an APK to create metadata for."},
    {"web.preview", "Preview"},
    {"web.preview_title", "Publish preview"},
    {"web.publish_now", "Publish now"},
    {"web.published", "Published apps"},
    {"web.published_badge", "published"},
    {"web.repo", "Repository"},
    {"web.rescan", "Rescan APKs"},
    {"web.save", "Save"},
    {"web.save_failed", "cannot save metadata: {}"},
    {"web.save_rewrite_hint", "Saving rewrites the YAML file; comments and key order are not preserved."},
    {"web.saved", "Metadata saved."},
    {"web.sev_block", "ERROR"},
    {"web.sev_ok", "OK"},
    {"web.sev_warn", "WARN"},
    {"web.signer", "Signer"},
    {"web.size", "Size"},
    {"web.status", "Status"},
    {"web.title", "F-Droid repository"},
    {"web.version", "Version"},
    {"web.versions", "Versions"},
    {"web.versions_incoming", "Versions in the build directory"},
    {"web.versions_published", "Published versions"},
    {"web.apps", "Apps"},
    {"web.back_to_sources", "Back to sources"},
    {"web.back_to_upload", "Back to upload"},
    {"web.base", "Repository base"},
    {"web.checks_intro", "Checks for {} scanned APK(s)."},
    {"web.created", "Created"},
    {"web.err_no_selection", "No APK selected; check at least one entry."},
    {"web.files", "Files"},
    {"web.icons", "Icons"},
    {"web.job_id", "Job"},
    {"web.job_kind", "Kind"},
    {"web.job_state_done", "done"},
    {"web.job_state_failed", "failed"},
    {"web.job_state_running", "running"},
    {"web.jobs_none", "No jobs yet."},
    {"web.jobs_title", "Jobs"},
    {"web.key_created", "Signing key created."},
    {"web.key_failed", "Key or repository operation failed; see output below."},
    {"web.nav_checks", "Checks"},
    {"web.nav_jobs", "Jobs"},
    {"web.nav_preflight", "Preflight"},
    {"web.nav_repo", "Repository"},
    {"web.nav_settings", "Settings"},
    {"web.nav_sources", "Sources"},
    {"web.nav_upload", "Upload"},
    {"web.nav_verify", "Verify"},
    {"web.preflight_intro", "Preflight checks for repository {}."},
    {"web.preview.ack", "I acknowledge the warnings above"},
    {"web.preview.need_ack", "Please acknowledge the warnings before publishing."},
    {"web.preview.need_typed", "Please type the repository name to confirm the replacement."},
    {"web.preview.replace_disabled", "This would replace a published versionCode, but allow_replace is disabled."},
    {"web.preview.typed_label", "Repository name confirmation"},
    {"web.preview.warnings", "Warnings requiring acknowledgement"},
    {"web.preview_expired", "The preview expired or was already consumed."},
    {"web.preview_selected", "Preview selected"},
    {"web.repo_initialized", "Repository directories are ready."},
    {"web.run_verify", "Run repository verification"},
    {"web.select_all", "Select all"},
    {"web.select_none", "Select none"},
    {"web.settings_allow_disabled_algorithms", "Allow disabled signature algorithms"},
    {"web.settings_allow_replace", "Allow replacing the same versionCode"},
    {"web.settings_artifacts", "APK directory"},
    {"web.settings_auto_icon", "Extract missing launcher icons"},
    {"web.settings_bad_artifacts", "APK directory must not be empty"},
    {"web.settings_bad_int", "invalid integer"},
    {"web.settings_bad_language", "unsupported language"},
    {"web.settings_bad_value", "invalid value"},
    {"web.settings_clean", "Clean update (--clean)"},
    {"web.settings_conf_error", "config.yml error"},
    {"web.settings_confirm_required", "Please tick the confirmation checkbox first."},
    {"web.settings_create_key", "Create signing key"},
    {"web.settings_create_key_confirm", "Confirm running fdroid update --create-key"},
    {"web.settings_create_metadata", "Create missing metadata skeletons"},
    {"web.settings_debuggable", "Debuggable/testOnly APK"},
    {"web.settings_delete_unknown", "Delete unknown APKs/OBBs (--delete-unknown, destructive)"},
    {"web.settings_detail", "Diff detail"},
    {"web.settings_downgrade", "Version downgrade"},
    {"web.settings_duplicate", "Duplicate versionCode"},
    {"web.settings_file_name", "Non-canonical APK file name"},
    {"web.settings_init_repo", "Initialize repository directories"},
    {"web.settings_invalid", "Invalid settings"},
    {"web.settings_key_missing", "missing"},
    {"web.settings_key_ok", "readable"},
    {"web.settings_key_perm", "permissions are too open"},
    {"web.settings_key_unreadable", "not readable"},
    {"web.settings_language", "Default language (fallback when request has no preference)"},
    {"web.settings_listen", "Web listen address (restart to apply)"},
    {"web.settings_max_upload_files", "Maximum upload files"},
    {"web.settings_max_upload_mb", "Maximum upload size (MiB)"},
    {"web.settings_metadata", "Missing metadata"},
    {"web.settings_metadata_build", "Missing Builds entry"},
    {"web.settings_metadata_fields", "Missing metadata fields"},
    {"web.settings_policy", "Checks and policy"},
    {"web.settings_pretty", "Pretty index output (--pretty)"},
    {"web.settings_refresh_icon", "Refresh existing metadata icon from APK"},
    {"web.settings_rename_apks", "Rename APKs to canonical names (--rename-apks)"},
    {"web.settings_repo_archive", "Archive directory"},
    {"web.settings_repo_base", "Repository base directory"},
    {"web.settings_repo_config", "config.yml path"},
    {"web.settings_repo_dir", "Repo output directory"},
    {"web.settings_repo_exists", "Repository base exists"},
    {"web.settings_repo_index", "Index path"},
    {"web.settings_repo_metadata", "Metadata directory"},
    {"web.settings_repo_name", "Repository name"},
    {"web.settings_repo_section", "Repository and signing key"},
    {"web.settings_repo_unsigned", "Unsigned directory"},
    {"web.settings_resize_icons", "Resize oversized repo icons first (--icons)"},
    {"web.settings_saved", "Settings saved."},
    {"web.settings_scan_depth", "Scan depth (0 = unlimited)"},
    {"web.settings_show_unchanged", "Show unchanged items"},
    {"web.settings_signature", "Invalid APK signature"},
    {"web.settings_signer_mismatch", "Signer mismatch"},
    {"web.settings_target_sdk", "Target SDK below 23"},
    {"web.settings_title", "Settings"},
    {"web.settings_ui", "UI defaults"},
    {"web.settings_unchanged_fold", "Unchanged fold threshold"},
    {"web.settings_unsigned_apk", "Unsigned APK"},
    {"web.settings_update", "fdroid update options"},
    {"web.settings_use_date_from_apk", "Use APK date for added timestamp (--use-date-from-apk)"},
    {"web.settings_web", "Web server"},
    {"web.upload", "Upload"},
    {"web.upload_button", "Upload and scan"},
    {"web.upload_failed", "Upload failed."},
    {"web.upload_hint", "Uploaded APKs are stored in the cache directory; preview and publish them here without copying into the build directory."},
    {"web.upload_id", "Upload"},
    {"web.upload_limits", "Up to {} MiB and {} files per upload."},
    {"web.upload_no_files", "Select at least one file."},
    {"web.upload_none", "No uploads yet."},
    {"web.upload_not_found", "upload not found"},
    {"web.upload_not_ready", "Upload is not ready or failed scanning."},
    {"web.upload_pick", "Choose APK file(s)"},
    {"web.upload_recent", "Recent uploads"},
    {"web.upload_scanning", "Scanning APKs… results appear automatically when ready."},
    {"web.upload_status_failed", "failed"},
    {"web.upload_status_published", "published"},
    {"web.upload_status_ready", "ready"},
    {"web.upload_status_scanning", "scanning"},
    {"web.upload_status_uploaded", "uploaded"},
    {"web.upload_title", "Upload APKs"},
    {"web.upload_too_many", "Too many files in one upload."},
    {"web.uploaded", "APK(s) uploaded."},
    {"web.verify_intro", "Verified index {} ({} published APK(s))."},
    {"ui.tab_sources", "Sources"},
    {"ui.tab_checks", "Checks"},
    {"ui.tab_preview", "Preview"},
    {"ui.tab_preflight", "Preflight"},
    {"ui.tab_publish", "Publish"},
    {"ui.tab_repo", "Repository"},
    {"ui.quit", "q quit"},
    {"ui.tabs", "tab/1-6 switch"},
    {"ui.select", "space select"},
    {"ui.reload", "r reload"},
    {"ui.release", "enter release"},
    {"ui.toggle_unchanged", "u unchanged"},
    {"ui.detail", "d detail"},
    {"ui.scroll", "↑↓ scroll"},
    {"ui.language", "l language"},
    {"ui.no_repo", "No repository configured"},
    {"ui.no_config", "No config found: {}"},
    {"ui.config_error", "Config error: {}"},
    {"ui.repo", "repo"},
    {"ui.apps", "apps"},
    {"ui.selected_count", "selected"},
    {"ui.issues_count", "issues"},
    {"ui.added", "added"},
    {"ui.modified", "modified"},
    {"ui.status", "status"},
    {"ui.log", "log"},
    {"ui.empty_log", "Publish output appears here."},
    {"ui.publish_start", "Publishing {} APK(s)…"},
    {"ui.publish_done", "Publish completed. Check the log and verify."},
    {"ui.publish_failed", "Publish failed: {}"},
    {"ui.verify_running", "Verifying…"},
    {"ui.verify_ok", "Verification passed."},
    {"ui.verify_failed", "Verification failed."},
    {"ui.confirm_title", "Confirm publish"},
    {"ui.confirm_body", "Publish {} APK(s) to {}?"},
    {"ui.confirm_hint", "enter confirm   esc cancel"},
    {"ui.need_fix", "Fix blocking issues before publishing."},
    {"ui.need_fix_detail", "See the Checks/Preflight tabs for suggested fixes."},
    {"ui.repo_title", "Published apps"},
    {"ui.repo_empty", "Repository has not been published yet."},
    {"ui.repo_versions", "{} version(s)"},
    {"ui.repo_latest", "latest {}"},
    {"ui.no_selection", "Select at least one app in Sources."},
    {"ui.scanning", "Scanning…"},
    {"ui.scan_done", "{} APK(s) in {} app(s)"},
    {"ui.error", "Error"},
    {"ui.hint_tab", "1-6 switch tabs"},
    {"issue.suggestion", "Suggestion: {}"},
    {"hint.apk.unreadable", "Verify the APK is complete and readable with apksigner; make sure androguard is installed, then rebuild or re-download the file."},
    {"hint.apk.id", "Check that the APK has a valid package name and versionCode > 0, then rebuild it."},
    {"hint.apk.appid", "Android application ids may only contain letters, digits, '_' and '.'; fix the package id and rebuild."},
    {"hint.apk.file_name", "Rename the APK to <appid>_<versionCode>.apk, or relax [policy] file_name."},
    {"hint.apk.unsigned", "Sign the APK with apksigner, or set unsigned_apk = \"sign\" in [policy] (the metadata Builds entry must match the version)."},
    {"hint.apk.signature", "Re-sign the APK with a valid certificate using apksigner and check that the signature verifies."},
    {"hint.apk.duplicate", "Bump versionCode and rebuild; to replace a published version set allow_replace = true in [policy] and confirm with --typed <repo>; keep only one duplicate APK per batch."},
    {"hint.apk.downgrade", "Build with a versionCode higher than the latest published version, or adjust downgrade in [policy]."},
    {"hint.apk.debuggable", "Use a release build without debuggable/testOnly flags and re-sign it."},
    {"hint.apk.signer_mismatch", "Sign with the same key as previous releases, or add the new certificate SHA-256 to AllowedAPKSigningKeys in metadata."},
    {"hint.apk.target_sdk", "Raise targetSdkVersion to at least 23 with target >= minSdk, or adjust target_sdk in [policy]."},
    {"hint.meta.missing", "Create metadata/<appid>.yml (use New app in TUI/Web or the client metadata edit/upload commands), or enable create_metadata in [policy] to generate a skeleton."},
    {"hint.meta.invalid", "Fix metadata/<appid>.yml so it is valid YAML with a top-level mapping; Web edit or metadata upload rewrites it atomically."},
    {"hint.meta.fields", "Fill in Summary, Description, License and Categories in metadata/<appid>.yml, or adjust metadata_fields in [policy]."},
    {"hint.meta.build_disabled", "Remove disable: true for this versionCode from Builds in metadata/<appid>.yml."},
    {"hint.meta.build_missing", "Add a matching Builds entry for this versionCode in metadata/<appid>.yml, or adjust metadata_build in [policy]."},
    {"hint.meta.build_missing_sign", "Add a Builds entry for this versionCode (with versionName/commit as needed) to metadata/<appid>.yml so fdroid publish can sign it."},
    {"hint.preflight.base", "Set [[repo]].base to the existing, writable repository directory in the config file."},
    {"hint.preflight.tool", "Install the missing tools: sudo apt install fdroidserver apksigner default-jdk-headless python3 python3-yaml python3-pil androguard."},
    {"hint.preflight.pyyaml", "Install PyYAML: sudo apt install python3-yaml (or pip install pyyaml)."},
    {"hint.preflight.config", "Check that <base>/config.yml exists and is valid YAML, or initialize the repository with fdroid init."},
    {"hint.preflight.repo_url", "Set repo_url in config.yml to the full repository URL ending in /repo, e.g. https://example.org/fdroid/repo."},
    {"hint.preflight.keyalias", "Set repo_keyalias and keystore in config.yml, or configure repo_pubkey for a smartcard setup."},
    {"hint.preflight.keystorepass", "Set keystorepass/keypass in config.yml or export FDROID_KEY_STORE_PASS."},
    {"hint.preflight.keystore", "Fix the keystore path/permissions in config.yml, or generate a key with fdroid update --create-key."},
    {"hint.preflight.cache", "Make the cache directory writable (default ~/.cache/fdroid-repo-tool or FRT_CACHE); under systemd set XDG_CACHE_HOME appropriately."},
    {"hint.preflight.space", "Free disk space: keep at least 1.5x the APK size plus 8 MiB available."},
    {"hint.preflight.index", "Fix the [[repo]].index path or restore index-v2.json; make sure it is a readable regular file."},
    {"hint.verify.index", "Re-run fdroid update / release, or restore index-v2.json from backup if the index is corrupt."},
    {"hint.verify.entry", "Re-run fdroid update to regenerate entry.json/entry.jar with a valid signature, or restore them from backup."},
    {"hint.verify.diff", "Re-run fdroid update to regenerate the diff files, or remove stale diff references from entry.json."},
    {"hint.verify.app", "Publish the APK again and verify the index and repo files were not modified manually."},
    {"hint.verify.file", "Restore the published APK into repo/ or re-publish; avoid deleting files referenced by the index."},
    {"hint.verify.hash", "The APK on disk differs from the index: restore the original file or re-publish to regenerate the index."},
    {"hint.verify.signer", "Re-publish with the original signing key, or update metadata/index through a proper release."},
    {"hint.verify.icon", "Provide metadata/<appid>/en-US/icon.png (or jpg/jpeg) and re-publish, or check the repo icon files and hashes."},
    {"hint.generic", "Fix the reported problem and re-run check/preflight; see the detail for the affected file."},
    {"c.yes", "yes"},
    {"c.no", "no"},
    {"c.unknown", "unknown"},
    {"c.none", "none"},
    {"c.none.paren", "(none)"},
    {"c.target", "Target"},
    {"c.default", "default"},
    {"c.error", "Error"},
    {"c.cfg.not_found", "client config not found: {}"},
    {"c.cfg.parse", "cannot parse client config {}: {}"},
    {"c.cfg.read", "cannot read client config {}: {}"},
    {"c.cfg.bad_lang", "invalid language in client config: {}"},
    {"c.http.network", "network error"},
    {"c.http.empty_address", "server address is empty"},
    {"c.http.unix_path", "unix: server needs a socket path"},
    {"c.http.https", "https:// is not supported; use http://127.0.0.1:<port> or unix:/path"},
    {"c.http.scheme", "server address must start with http:// or unix:"},
    {"c.http.no_host", "server address has no host"},
    {"c.http.bad_chars", "server address contains invalid characters"},
    {"c.http.query", "server address must not contain a query or fragment"},
    {"c.http.ipv6_unterminated", "unterminated IPv6 address in server address"},
    {"c.http.ipv6_chars", "invalid characters after IPv6 address"},
    {"c.http.ipv6_brackets", "put IPv6 addresses in brackets, e.g. http://[::1]:8080"},
    {"c.http.bad_port", "invalid port: {}"},
    {"c.http.bad_json", "invalid JSON response: {}"},
    {"c.http.request_failed", "request failed"},
    {"c.http.socket_too_long", "unix socket path is too long"},
    {"c.http.connect_failed", "cannot connect to {}"},
    {"c.http.resolve_failed", "cannot resolve {}: {}"},
    {"c.http.bad_response", "malformed HTTP response: {}"},
    {"c.http.response_too_large", "server response is too large"},
    {"c.http.job_timeout", "job {} timed out"},
    {"c.http.no_files", "no files selected"},
    {"c.http.job_failed", "job {} failed"},
    {"c.http.open_failed", "cannot open {}"},
    {"c.err.value", "{} needs a value"},
    {"c.err.unknown_opt", "unknown option: {}"},
    {"c.err.opt_no_value", "option does not take a value: {}"},
    {"c.err.bad_lang", "invalid language: {} (use zh-CN, en-US or auto)"},
    {"c.err.request_failed", "request failed"},
    {"c.err.no_command", "no command specified"},
    {"c.err.server_address", "invalid server address '{}': {}"},
    {"c.err.unknown_command", "unknown command: {}"},
    {"c.progress.canceled", "Canceled."},
    {"c.err.usage", "error: {}"},
    {"c.err.run_help", "Run 'fdroid-repo-client --help' for usage."},
    {"c.err.api_code", "error [{}]: {}"},
    {"c.err.api", "error: {}"},
    {"c.err.no_files", "no files specified"},
    {"c.err.too_many_files", "too many files: the server accepts at most {} per upload"},
    {"c.err.upload_too_large", "upload exceeds the server size limit ({})"},
    {"c.err.file_not_found", "file not found: {}"},
    {"c.err.file_directory", "directories are not supported; pass individual files: {}"},
    {"c.err.file_regular", "not a regular file: {}"},
    {"c.err.file_size", "cannot read file size for {}: {}"},
    {"c.err.file_name", "invalid file name: {}"},
    {"c.err.invalid_upload_response", "upload response is missing upload_id or job_id"},
    {"c.err.invalid_publish_response", "publish response is missing job_id"},
    {"c.err.preview_blocked", "preview is blocked; fix blocking issues before publishing"},
    {"c.err.publish_canceled_ack", "publish canceled; warnings were not acknowledged"},
    {"c.err.ack_required", "warnings need acknowledgement; pass --ack"},
    {"c.err.replace_canceled", "publish canceled; replacement not confirmed"},
    {"c.err.replace_hint", "same-version replacement requires typing {}; pass --typed {}"},
    {"c.err.replace_mismatch", "typed text does not match \"{}\""},
    {"c.err.publish_canceled", "publish canceled"},
    {"c.err.yes_required", "confirmation required; pass --yes to publish"},
    {"c.err.info_args", "info takes no arguments"},
    {"c.err.repos_args", "repos takes no arguments"},
    {"c.err.apps_args", "apps takes no arguments"},
    {"c.err.app_id", "app needs an appid"},
    {"c.err.upload_no_files", "upload needs at least one file"},
    {"c.err.uploads_args", "uploads takes no arguments"},
    {"c.err.upload_show_id", "upload-show needs an upload id (or choose from the list)"},
    {"c.err.preview_show_id", "preview show needs a preview id"},
    {"c.err.preview_id", "preview requires an upload id, --app <appid> or 'show <id>'"},
    {"c.err.version_code_single", "--version-code only supports a single app"},
    {"c.err.preview_id_empty", "--preview needs an id"},
    {"c.err.publish_mutual", "--upload, --preview and --app are mutually exclusive"},
    {"c.err.publish_preview_files", "--preview cannot be combined with files"},
    {"c.err.publish_upload_files", "--upload cannot be combined with files"},
    {"c.err.publish_input", "publish needs files, --app, --upload <id> or --preview <id>"},
    {"c.err.publish_target_scope", "--app/--version-code only apply when creating a new preview"},
    {"c.err.upload_id_empty", "--upload needs an id"},
    {"c.err.job_id", "job needs a job id"},
    {"c.err.metadata_need_sub", "metadata needs a subcommand: show, edit, upload"},
    {"c.err.metadata_show_id", "metadata show needs an appid"},
    {"c.err.metadata_edit_args", "metadata edit needs <appid> and at least one field option"},
    {"c.err.metadata_upload_args", "metadata upload needs <appid> <file.yml>"},
    {"c.err.operation_canceled", "operation canceled."},
    {"c.progress.uploading_files", "Uploading {} file(s) ({})…"},
    {"c.progress.uploading", "Uploaded {}"},
    {"c.progress.upload_started", "Upload {} started; waiting for scan…"},
    {"c.progress.publishing", "Publishing…"},
    {"c.progress.published", "Published: {}"},
    {"c.progress.metadata_saved", "metadata saved: {}"},
    {"c.prompt.hint_single", "Up/Down select, Enter confirm, type to filter, Esc cancel"},
    {"c.prompt.hint_multi", "Up/Down move, Space toggle, Enter confirm, type to filter, Esc cancel"},
    {"c.prompt.selected_count", "{} of {} selected"},
    {"c.prompt.total_count", "{} item(s)"},
    {"c.prompt.query_number", "numbers: {}"},
    {"c.prompt.query_filter", "filter: {}"},
    {"c.prompt.no_match", "no match"},
    {"c.prompt.window", "{}-{} / {}"},
    {"c.prompt.selected", "selected: {}"},
    {"c.prompt.no_choices", "no choices available"},
    {"c.prompt.select", "Select"},
    {"c.prompt.multi", "Enter numbers (space/comma separated, all for everything)"},
    {"c.prompt.invalid", "invalid selection, try again"},
    {"c.prompt.files", "File paths (space separated)"},
    {"c.prompt.publish_mode_title", "Choose publish source"},
    {"c.prompt.publish_mode_upload", "Use an existing upload"},
    {"c.prompt.publish_mode_preview", "Use an existing preview"},
    {"c.prompt.publish_mode_app", "Choose a scanned app"},
    {"c.prompt.publish_mode_files", "Upload APK files"},
    {"c.prompt.cancel", "Cancel"},
    {"c.prompt.choose_upload_title", "Choose an upload"},
    {"c.prompt.choose_upload_apps_title", "Choose apps to preview (space to multi-select)"},
    {"c.prompt.choose_preview_title", "Choose a preview"},
    {"c.prompt.choose_job_title", "Choose a job"},
    {"c.prompt.choose_app_title", "Choose an app"},
    {"c.prompt.choose_metadata_action", "Metadata action"},
    {"c.prompt.metadata_show", "Show metadata"},
    {"c.prompt.metadata_edit", "Edit metadata"},
    {"c.prompt.metadata_upload", "Upload metadata YAML"},
    {"c.prompt.metadata_appid", "appid"},
    {"c.prompt.metadata_file", "YAML file path"},
    {"c.prompt.metadata_field", "{} (empty keeps current)"},
    {"c.prompt.metadata_categories", "Categories (comma separated, empty keeps current)"},
    {"c.prompt.menu", "Enter selection"},
    {"c.confirm.ack_prompt", "Preview has warnings; continue? [y/N] "},
    {"c.confirm.replace_prompt", "Same-version replacement: type {} to confirm: "},
    {"c.confirm.publish_prompt", "Publish {}? [y/N] "},
    {"c.notify.publish_failed", "Publish failed"},
    {"c.notify.publish_complete", "Publish complete"},
    {"c.notify.publish_complete_body", "{} published"},
    {"c.notify.metadata_saved", "Metadata saved"},
    {"c.menu.title", "fdroid-repo-client menu"},
    {"c.menu.upload", "Upload APKs"},
    {"c.menu.uploads", "List uploads"},
    {"c.menu.upload_show", "Show upload"},
    {"c.menu.preview", "Create preview"},
    {"c.menu.publish", "Preview and publish"},
    {"c.menu.jobs", "View job"},
    {"c.menu.apps", "List scanned apps"},
    {"c.menu.app", "Show app"},
    {"c.menu.metadata", "Edit/upload metadata"},
    {"c.menu.repos", "List repos"},
    {"c.menu.info", "Service info"},
    {"c.menu.quit", "Quit"},
    {"c.label.extracting", "extracting"},
    {"c.label.uploaded", "uploaded"},
    {"c.label.scanning", "scanning"},
    {"c.label.ready", "ready"},
    {"c.label.failed", "failed"},
    {"c.label.published", "published"},
    {"c.label.queued", "queued"},
    {"c.label.running", "running"},
    {"c.label.done", "done"},
    {"c.label.upload", "upload"},
    {"c.label.publish", "publish"},
    {"c.label.metadata", "metadata"},
    {"c.label.rescan", "rescan"},
    {"c.label.new", "new"},
    {"c.label.upgrade", "upgrade"},
    {"c.label.downgrade", "downgrade"},
    {"c.label.same", "same"},
    {"c.label.ok", "ok"},
    {"c.label.warn", "warn"},
    {"c.label.block", "block"},
    {"c.info.api_version", "API version: {}"},
    {"c.info.features", "Features: {}"},
    {"c.info.max_upload", "Max upload: {}"},
    {"c.info.max_json", "Max JSON body: {}"},
    {"c.info.max_files", "Max files: {}"},
    {"c.info.repo", "Active repo: {} ({})"},
    {"c.repos.title", "Repositories:"},
    {"c.repos.none", "No repositories configured."},
    {"c.repos.error", "error: {}"},
    {"c.repos.published", "published apps: {}"},
    {"c.repos.index_ok", "index ok"},
    {"c.repos.index_bad", "index unavailable"},
    {"c.preview.none", "No previews."},
    {"c.jobs.none", "No jobs."},
    {"c.apps.title", "Scanned apps:"},
    {"c.apps.none", "No apps found."},
    {"c.apps.header", "Status"},
    {"c.apps.name", "Name"},
    {"c.apps.version", "Version"},
    {"c.apps.meta", "metadata"},
    {"c.apps.apk", "APK"},
    {"c.apps.published", "published"},
    {"c.app.title", "App {}"},
    {"c.app.name", "Name: {}"},
    {"c.app.status", "Status: {}"},
    {"c.app.metadata", "metadata: {} ({})"},
    {"c.app.metadata_error", "metadata error: {}"},
    {"c.app.apks", "APKs:"},
    {"c.app.published", "Published versions:"},
    {"c.app.metadata_fields", "Metadata:"},
    {"c.app.id", "package: {}"},
    {"c.app.version_code", "versionCode: {}"},
    {"c.app.version_name", "versionName: {}"},
    {"c.app.signer", "signer: {}"},
    {"c.app.size", "size: {}"},
    {"c.app.missing", "(not set)"},
    {"c.uploads.title", "Uploads:"},
    {"c.uploads.none", "No uploads."},
    {"c.uploads.id", "ID"},
    {"c.uploads.created", "Created"},
    {"c.uploads.status", "Status"},
    {"c.uploads.files", "Files"},
    {"c.uploads.apks", "APKs"},
    {"c.uploads.size", "Size"},
    {"c.uploads.error_line", "    ! {}"},
    {"c.upload.title", "Upload {}"},
    {"c.upload.created", "Created: {}"},
    {"c.upload.status", "Status: {}"},
    {"c.upload.error", "Error: {}"},
    {"c.upload.bytes", "Size: {} ({} bytes)"},
    {"c.upload.files", "Files:"},
    {"c.upload.file_line", "  {}  {}  {}"},
    {"c.upload.apks", "Usable APKs:"},
    {"c.upload.apk_line", "  {}  {} ({})  {}"},
    {"c.preview.title", "Preview {}"},
    {"c.preview.upload", "Upload: {}"},
    {"c.preview.app", "App: {}"},
    {"c.preview.created", "Created: {}"},
    {"c.preview.expires", "Expires: {}"},
    {"c.preview.status", "Status: {}"},
    {"c.preview.status_blocked", "BLOCKED"},
    {"c.preview.status_ready", "ready"},
    {"c.preview.needs_ack", " (warnings need ack)"},
    {"c.preview.replace", " (same-version replacement)"},
    {"c.preview.replace_disabled", "same-version replacement is disabled (allow_replace=false)"},
    {"c.preview.warnings", "Warnings:"},
    {"c.preview.suggestion", "Suggestion: {}"},
    {"c.preview.checks", "Checks: {} ok, {} warning(s), {} blocking"},
    {"c.preview.preflight", "Preflight:"},
    {"c.preview.diff", "Diff: +{} ~{} -{} ={}"},
    {"c.preview.no_visible_changes", "  (no visible changes)"},
    {"c.preview.commands", "Commands:"},
    {"c.preview.copies", "APK copies:"},
    {"c.preview.create_metadata", "Metadata to create:"},
    {"c.preview.icons", "Icons:"},
    {"c.preview.signs_unsigned", "Will sign {} unsigned APK(s)"},
    {"c.preview.plan_error", "Plan error: {}"},
    {"c.preview.confirm", "Replacement confirmation text: {}"},
    {"c.preview.apks", "APKs:"},
    {"c.preview.verify", "Verify:"},
    {"c.job.title", "Job {}"},
    {"c.job.kind", "Kind: {}"},
    {"c.job.state", "State: {}"},
    {"c.job.progress", "Progress: {}%"},
    {"c.job.created", "Created: {}"},
    {"c.job.error", "Error: {}"},
    {"c.job.result", "Result: {}"},
    {"c.job.upload", "Upload: {}"},
    {"c.job.rolled_back", "rolled back"},
    {"c.job.ok", "ok: {}"},
    {"c.job.log", "Log:"},
    {"c.job.verify", "Verification issues:"},
    {"c.tree.index", "index {}"},
    {"c.tree.files_changed", "{}/{} file(s) changed"},
    {"c.metadata.title", "Metadata {}"},
    {"c.metadata.exists", "exists: {}"},
    {"c.metadata.ok", "ok: {}"},
    {"c.metadata.error", "error: {}"},
    {"c.metadata.field", "{}: {}"},
    {"c.metadata.builds", "Builds:"},
    {"c.metadata.build_line", "  versionCode={} versionName={}"},
    {"c.metadata.saved", "Saved metadata: {}"},
    {"c.help.main", "Usage:\n  fdroid-repo-client [global options] <command> [args...]\n  fdroid-repo-client [global options] menu\n\nCommands:\n  info                         Service version, features and limits\n  repos                        List configured repositories\n  apps                         List scanned apps\n  app [appid]                  App details\n  upload <file.apk>...         Upload APKs and wait for scanning\n  uploads                      List uploads\n  upload-show [id]             Upload details\n  preview [upload-id|--app id] Create preview (use 'show <id>' to view)\n  publish [options] [file.apk]... Preview, confirm and publish\n  job [id] [--follow]          Show an async job\n  metadata show|edit|upload    Show, edit or upload metadata\n  menu                         Interactive menu\n\nGlobal options:\n  -s, --server <url>     Server address (http:// or unix:)\n  -c, --config <path>    Client config file\n      --lang <code>      Output language: zh-CN|en-US|auto\n      --json             Emit one JSON document on stdout (errors on stderr)\n      --no-notify        Disable desktop notifications\n  -q, --quiet            Suppress progress and streamed job logs\n      --non-interactive  Script mode (alias --script): implies --json, no prompts\n      --show-unchanged   Show unchanged entries in the preview tree\n  -V, --version          Show version\n  -h, --help             Show help; also 'help <command>'\n"},
    {"c.help.info", "Usage: fdroid-repo-client info\n\nShows server version, API version, features, limits and active repo.\n"},
    {"c.help.repos", "Usage: fdroid-repo-client repos\n\nLists configured repositories and index status.\n"},
    {"c.help.apps", "Usage: fdroid-repo-client apps\n\nLists apps scanned from the artifacts directory.\n"},
    {"c.help.app", "Usage: fdroid-repo-client app [appid]\n\nShows app APKs, metadata and published versions.\n"},
    {"c.help.upload", "Usage: fdroid-repo-client upload <file.apk>...\n\nUploads APKs (multipart field 'files'), waits for background scanning and shows the result.\n"},
    {"c.help.uploads", "Usage: fdroid-repo-client uploads\n\nLists uploads from the current server session.\n"},
    {"c.help.upload_show", "Usage: fdroid-repo-client upload-show [upload-id]\n\nShows upload details; selects interactively if the id is omitted.\n"},
    {"c.help.preview", "Usage:\n  fdroid-repo-client preview [upload-id] [--app <appid> | --appids a,b]\n  fdroid-repo-client preview --app <appid> [--version-code N]\n  fdroid-repo-client preview show [preview-id]\n\nCreate or view a release preview. Previews expire after one hour and can be published once.\n"},
    {"c.help.publish", "Usage:\n  fdroid-repo-client publish [--ack] [--typed <text>] [--yes] [--dry-run] <file.apk>...\n  fdroid-repo-client publish --upload <upload-id> [options]\n  fdroid-repo-client publish --preview <preview-id> [options]\n  fdroid-repo-client publish --app <appid> [options]\n\nCreates a preview and publishes after confirmation. --dry-run only creates and shows the preview.\nA blocked preview exits with 1; warnings need --ack; same-version replacement needs --typed\nmatching the preview confirm_text (repository name); final publishing needs --yes\n(or interactive confirmation).\n"},
    {"c.help.job", "Usage: fdroid-repo-client job [job-id] [--follow]\n\nShows job state and log; --follow polls until completion.\n"},
    {"c.help.metadata", "Usage:\n  fdroid-repo-client metadata show <appid>\n  fdroid-repo-client metadata edit <appid> [--name V] [--summary V] [--description V]\n      [--license V] [--categories a,b] [--source-code URL] [--issue-tracker URL]\n      [--website URL] [--author-name V] [--version-code N] [--version-name V]\n  fdroid-repo-client metadata upload <appid> <file.yml>\n\nShow, edit or upload metadata/<appid>.yml. Editing preserves untouched fields;\nupload validates that the YAML top level is a mapping before atomic replacement.\n"},
};

const std::map<std::string, const Entry*>& table() {
  static const std::map<std::string, const Entry*> t = [] {
    std::map<std::string, const Entry*> m;
    for (const auto& e : kEntries) m.emplace(e.key, &e);
    return m;
  }();
  return t;
}

thread_local Lang g_lang = Lang::En;

std::string TrimAscii(const std::string& value) {
  std::size_t begin = 0;
  while (begin < value.size() &&
         (value[begin] == ' ' || value[begin] == '\t' ||
          value[begin] == '\r' || value[begin] == '\n')) {
    ++begin;
  }
  std::size_t end = value.size();
  while (end > begin && (value[end - 1] == ' ' || value[end - 1] == '\t' ||
                         value[end - 1] == '\r' || value[end - 1] == '\n')) {
    --end;
  }
  return value.substr(begin, end - begin);
}

std::string LowerAscii(std::string value) {
  for (char& c : value) {
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  }
  return value;
}

std::string NormalizeTag(const std::string& raw) {
  std::string value = TrimAscii(raw);
  const std::size_t dot = value.find('.');
  if (dot != std::string::npos) value.resize(dot);
  const std::size_t at = value.find('@');
  if (at != std::string::npos) value.resize(at);
  const std::size_t colon = value.find(':');
  if (colon != std::string::npos) value.resize(colon);
  value = LowerAscii(value);
  std::string out;
  bool last_dash = true;
  for (char c : value) {
    if (c == '_') c = '-';
    if (c == '-') {
      if (last_dash) continue;
      last_dash = true;
      out.push_back(c);
    } else if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
      last_dash = false;
      out.push_back(c);
    } else {
      return {};
    }
  }
  while (!out.empty() && out.back() == '-') out.pop_back();
  if (out == "c" || out == "posix") return {};
  if (out == "zh") return "zh-cn";
  if (out == "en") return "en-us";
  return out;
}

std::string CanonicalTag(const std::string& normalized) {
  if (normalized == "zh-cn") return "zh-CN";
  if (normalized == "en-us") return "en-US";
  std::string out;
  std::size_t start = 0;
  bool first = true;
  while (start <= normalized.size()) {
    std::size_t dash = normalized.find('-', start);
    std::string part = normalized.substr(
        start, dash == std::string::npos ? std::string::npos : dash - start);
    if (!first && part.size() == 2 &&
        std::all_of(part.begin(), part.end(),
                    [](unsigned char c) { return std::isalpha(c); })) {
      part[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(part[0])));
      part[1] = static_cast<char>(std::toupper(static_cast<unsigned char>(part[1])));
    } else if (!first && part.size() == 4 &&
               std::all_of(part.begin(), part.end(),
                           [](unsigned char c) { return std::isalpha(c); })) {
      part[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(part[0])));
    }
    if (!out.empty()) out.push_back('-');
    out += part;
    first = false;
    if (dash == std::string::npos) break;
    start = dash + 1;
  }
  return out;
}

std::string EnvValue(const char* name) {
  const char* value = std::getenv(name);
  return value == nullptr ? std::string{} : std::string(value);
}

std::string ExecutableDir() {
#ifdef __linux__
  char buffer[PATH_MAX];
  const ssize_t length = readlink("/proc/self/exe", buffer, sizeof(buffer) - 1);
  if (length > 0) {
    buffer[length] = '\0';
    return std::filesystem::path(buffer).parent_path().string();
  }
#endif
  return {};
}

std::vector<std::string> BuildLocaleDirs() {
  std::vector<std::string> dirs;
  auto add = [&dirs](const std::filesystem::path& path) {
    if (path.empty()) return;
    const std::string value = path.lexically_normal().string();
    if (value.empty()) return;
    if (std::find(dirs.begin(), dirs.end(), value) == dirs.end()) {
      dirs.push_back(value);
    }
  };

  const std::string override_dir = TrimAscii(EnvValue("FRT_LOCALE_DIR"));
  if (!override_dir.empty()) add(override_dir);
  const std::string po_override = TrimAscii(EnvValue("FRT_PO_DIR"));
  if (!po_override.empty()) add(po_override);

  const std::string exe_dir = ExecutableDir();
  if (!exe_dir.empty()) {
    const std::filesystem::path base(exe_dir);
    add(base / "po");
    add(base / "locale");
    add(base.parent_path() / "po");
    add(base.parent_path() / "share" / "fdroid-repo-tool" / "po");
  }
  add("/usr/local/share/fdroid-repo-tool/po");
  add("/usr/share/fdroid-repo-tool/po");
  if (FRT_INSTALL_PO_DIR[0] != '\0') add(std::filesystem::path(FRT_INSTALL_PO_DIR));
  if (FRT_PO_DIR[0] != '\0') add(std::filesystem::path(FRT_PO_DIR));
  return dirs;
}

const std::vector<std::string>& LocaleDirs() {
  static const std::vector<std::string> dirs = BuildLocaleDirs();
  return dirs;
}

std::string NormalizeLocaleKey(const std::string& tag) {
  std::string key = LowerAscii(TrimAscii(tag));
  for (char& c : key) {
    if (c == '-') c = '_';
  }
  return key;
}

std::vector<std::string> CandidateLocaleKeys(const std::string& normalized) {
  std::vector<std::string> keys;
  auto add = [&keys](const std::string& key) {
    if (key.empty()) return;
    if (std::find(keys.begin(), keys.end(), key) == keys.end()) keys.push_back(key);
  };
  const std::string key = NormalizeLocaleKey(normalized);
  add(key);
  const std::size_t dash = key.find('_');
  const std::string base = dash == std::string::npos ? key : key.substr(0, dash);
  if (base == "zh") {
    const bool traditional = key.find("hant") != std::string::npos ||
                             key.find("tw") != std::string::npos ||
                             key.find("hk") != std::string::npos ||
                             key.find("mo") != std::string::npos;
    if (traditional) {
      add("zh_hant");
      add("zh_tw");
      add("zh_hk");
      add("zh_cn");
    } else {
      add("zh_hans");
      add("zh_cn");
      add("zh_sg");
    }
    add("zh");
    return keys;
  }
  add(base);
  return keys;
}

std::string FindCatalogFile(const std::string& normalized) {
  namespace fs = std::filesystem;
  const std::vector<std::string> keys = CandidateLocaleKeys(normalized);
  for (const std::string& dir : LocaleDirs()) {
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) continue;
    std::unordered_map<std::string, std::string> index;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
      if (!it->is_regular_file(ec)) continue;
      const fs::path& path = it->path();
      if (LowerAscii(path.extension().string()) != ".po") continue;
      index.emplace(NormalizeLocaleKey(path.stem().string()), path.string());
    }
    for (const std::string& key : keys) {
      const auto found = index.find(key);
      if (found != index.end()) return found->second;
    }
  }
  return {};
}

bool LanguageExists(const std::string& normalized) {
  if (normalized == "en-us") return true;
  if (normalized.empty()) return false;
  return !FindCatalogFile(normalized).empty();
}

std::string LocaleFromEnv() {
  std::string raw;
  for (const char* name : {"LC_ALL", "LC_MESSAGES", "LANGUAGE", "LANG"}) {
    raw = EnvValue(name);
    if (!raw.empty()) break;
  }
  return NormalizeTag(raw);
}

// ---------------------------------------------------------------------------
// Minimal gettext .po reader (msgctxt = message key)
// ---------------------------------------------------------------------------

std::string DecodePoString(const std::string& input, bool& ok) {
  ok = true;
  if (input.size() < 2 || input.front() != '"' || input.back() != '"') {
    ok = false;
    return {};
  }
  std::string out;
  for (std::size_t i = 1; i + 1 < input.size(); ++i) {
    const char c = input[i];
    if (c != '\\') {
      out.push_back(c);
      continue;
    }
    if (i + 2 > input.size()) {
      ok = false;
      break;
    }
    const char escape = input[++i];
    switch (escape) {
      case 'n': out.push_back('\n'); break;
      case 't': out.push_back('\t'); break;
      case 'r': out.push_back('\r'); break;
      case 'a': out.push_back('\a'); break;
      case 'b': out.push_back('\b'); break;
      case 'f': out.push_back('\f'); break;
      case 'v': out.push_back('\v'); break;
      case '"': out.push_back('"'); break;
      case '\\': out.push_back('\\'); break;
      case 'x': {
        unsigned value = 0;
        int digits = 0;
        while (i + 1 < input.size() - 1 && digits < 2) {
          const char h = input[i + 1];
          unsigned digit = 0;
          if (h >= '0' && h <= '9') digit = static_cast<unsigned>(h - '0');
          else if (h >= 'a' && h <= 'f') digit = static_cast<unsigned>(h - 'a' + 10);
          else if (h >= 'A' && h <= 'F') digit = static_cast<unsigned>(h - 'A' + 10);
          else break;
          value = value * 16 + digit;
          ++i;
          ++digits;
        }
        if (digits > 0) out.push_back(static_cast<char>(value));
        break;
      }
      default:
        if (escape >= '0' && escape <= '7') {
          unsigned value = static_cast<unsigned>(escape - '0');
          for (int n = 0; n < 2 && i + 1 < input.size() - 1; ++n) {
            const char o = input[i + 1];
            if (o < '0' || o > '7') break;
            value = value * 8 + static_cast<unsigned>(o - '0');
            ++i;
          }
          out.push_back(static_cast<char>(value));
        } else {
          out.push_back(escape);
        }
        break;
    }
  }
  return out;
}

struct Catalog {
  std::unordered_map<std::string, std::string> entries;  // msgctxt -> msgstr
};

std::shared_ptr<Catalog> ParsePoFile(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return nullptr;
  auto catalog = std::make_shared<Catalog>();
  std::string raw;
  bool first_line = true;
  std::string msgctxt;
  std::string msgid;
  std::string msgstr;
  std::string current_field;
  bool fuzzy = false;
  bool obsolete = false;
  bool seen_msgid = false;
  bool seen_msgstr = false;

  auto reset = [&]() {
    msgctxt.clear();
    msgid.clear();
    msgstr.clear();
    current_field.clear();
    fuzzy = false;
    obsolete = false;
    seen_msgid = false;
    seen_msgstr = false;
  };
  auto finish = [&]() {
    if (seen_msgid && seen_msgstr && !fuzzy && !obsolete && !msgctxt.empty() &&
        !msgstr.empty()) {
      catalog->entries[msgctxt] = msgstr;
    }
    reset();
  };

  while (std::getline(in, raw)) {
    if (first_line) {
      first_line = false;
      if (raw.size() >= 3 && static_cast<unsigned char>(raw[0]) == 0xEF &&
          static_cast<unsigned char>(raw[1]) == 0xBB &&
          static_cast<unsigned char>(raw[2]) == 0xBF) {
        raw.erase(0, 3);
      }
    }
    if (!raw.empty() && raw.back() == '\r') raw.pop_back();
    const std::string line = TrimAscii(raw);
    if (line.empty()) {
      finish();
      continue;
    }
    if (line.rfind("#~", 0) == 0) {
      if (seen_msgid || seen_msgstr || !msgctxt.empty()) finish();
      continue;
    }
    if (line.rfind("#,", 0) == 0) {
      if (line.find("fuzzy") != std::string::npos) fuzzy = true;
      continue;
    }
    if (line[0] == '#') continue;
    if (line.rfind("msgctxt", 0) == 0) {
      current_field = "msgctxt";
      const std::size_t quote = line.find('"');
      if (quote != std::string::npos) {
        bool ok = false;
        msgctxt += DecodePoString(line.substr(quote), ok);
      }
      continue;
    }
    if (line.rfind("msgid_plural", 0) == 0) {
      current_field = "msgid_plural";
      continue;
    }
    if (line.rfind("msgid", 0) == 0) {
      if (seen_msgid) finish();
      current_field = "msgid";
      seen_msgid = true;
      const std::size_t quote = line.find('"');
      if (quote != std::string::npos) {
        bool ok = false;
        msgid += DecodePoString(line.substr(quote), ok);
      }
      continue;
    }
    if (line.rfind("msgstr", 0) == 0) {
      const std::size_t quote = line.find('"');
      const std::string prefix = quote == std::string::npos
                                     ? line
                                     : line.substr(0, quote);
      const bool plural = prefix.find('[') != std::string::npos;
      const bool first_plural = !plural || line.rfind("msgstr[0]", 0) == 0;
      current_field = first_plural ? "msgstr" : "ignored";
      if (first_plural) {
        seen_msgstr = true;
        if (quote != std::string::npos) {
          bool ok = false;
          msgstr += DecodePoString(line.substr(quote), ok);
        }
      }
      continue;
    }
    if (line[0] == '"') {
      bool ok = false;
      const std::string value = DecodePoString(line, ok);
      if (!ok) continue;
      if (current_field == "msgctxt") msgctxt += value;
      else if (current_field == "msgid") msgid += value;
      else if (current_field == "msgstr") msgstr += value;
      continue;
    }
  }
  finish();
  return catalog;
}

std::shared_ptr<Catalog> CatalogForTag(const std::string& normalized) {
  if (normalized.empty() || normalized == "en-us") return nullptr;
  static std::mutex mu;
  static std::unordered_map<std::string, std::shared_ptr<Catalog>> cache;
  std::lock_guard<std::mutex> lock(mu);
  const auto found = cache.find(normalized);
  if (found != cache.end()) return found->second;
  const std::string file = FindCatalogFile(normalized);
  std::shared_ptr<Catalog> catalog =
      file.empty() ? nullptr : ParsePoFile(file);
  cache.emplace(normalized, catalog);
  return catalog;
}

}  // namespace

const Lang Lang::En = Lang("en-us");
const Lang Lang::Zh = Lang("zh-cn");

void set_language_setting(const std::string& setting) {
  std::string s = NormalizeTag(setting);
  if (s.empty() || s == "auto") s = LocaleFromEnv();
  if (!LanguageExists(s)) {
    const std::string env = LocaleFromEnv();
    if (LanguageExists(env)) s = env;
    else s = "en-us";
  }
  g_lang = Lang(s);
}

Lang current_language() { return g_lang; }

std::string language_code() { return CanonicalTag(g_lang.code); }

std::string normalize_language_tag(std::string raw) {
  std::string s = NormalizeTag(raw);
  if (s.empty() || !LanguageExists(s)) return {};
  return CanonicalTag(s);
}

bool language_available(const std::string& setting) {
  std::string s = NormalizeTag(setting);
  if (s.empty()) return false;
  return LanguageExists(s);
}

std::string language_label(const std::string& code) {
  const std::string tag = CanonicalTag(NormalizeTag(code));
  if (tag == "zh-CN") return "中文";
  if (tag == "en-US") return "EN";
  return tag.empty() ? code : tag;
}

const std::vector<std::string>& supported_languages() {
  static const std::vector<std::string> langs = [] {
    std::vector<std::string> out = {"auto", "en-US"};
    std::vector<std::string> discovered;
    namespace fs = std::filesystem;
    if (LanguageExists("zh-cn")) out.push_back("zh-CN");
    for (const std::string& dir : LocaleDirs()) {
      std::error_code ec;
      if (!fs::is_directory(dir, ec)) continue;
      for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
        const fs::path& path = it->path();
        if (LowerAscii(path.extension().string()) != ".po") continue;
        std::string norm = NormalizeTag(path.stem().string());
        if (norm.empty() || !LanguageExists(norm)) continue;
        const std::string tag = CanonicalTag(norm);
        if (tag == "en-US" || tag == "zh-CN") continue;
        if (std::find(discovered.begin(), discovered.end(), tag) == discovered.end()) {
          discovered.push_back(tag);
        }
      }
    }
    std::sort(discovered.begin(), discovered.end());
    for (const auto& tag : discovered) out.push_back(tag);
    return out;
  }();
  return langs;
}

std::string tr(std::string_view key) {
  auto it = table().find(std::string(key));
  if (it == table().end()) return std::string(key);
  if (g_lang.code != "en-us") {
    if (auto catalog = CatalogForTag(g_lang.code)) {
      const auto found = catalog->entries.find(std::string(key));
      if (found != catalog->entries.end() && !found->second.empty()) {
        return found->second;
      }
    }
  }
  return it->second->en;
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
