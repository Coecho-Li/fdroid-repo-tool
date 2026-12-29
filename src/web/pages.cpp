#include "pages.hpp"

#include <cstdint>
#include <ctime>
#include <sstream>

#include "checks.hpp"
#include "diff.hpp"
#include "i18n.hpp"
#include "web/http.hpp"

namespace frt::web {
namespace {

using std::string;
using std::vector;

const char* kStyle = R"CSS(
:root{color-scheme:light dark;--bg:#f4f6fb;--fg:#111827;--mut:#64748b;--line:#e2e8f0;
--card:#fff;--accent:#2563eb;--accent2:#1d4ed8;--bad:#dc2626;--warn:#d97706;--ok:#059669;
--code:#0f172a;--code-fg:#e2e8f0;--shadow:0 1px 2px rgba(15,23,42,.05),0 8px 24px rgba(15,23,42,.07);
--radius:14px}
@media (prefers-color-scheme:dark){:root{--bg:#0b1020;--fg:#e5e7eb;--mut:#94a3b8;
--line:#1e293b;--card:#111827;--accent:#60a5fa;--accent2:#3b82f6;--bad:#f87171;
--warn:#fbbf24;--ok:#34d399;--code:#020617;--shadow:0 1px 2px rgba(0,0,0,.3),0 8px 24px rgba(0,0,0,.28)}}
*{box-sizing:border-box}
html{scroll-behavior:smooth}
body{margin:0;background:radial-gradient(circle at 0 0,color-mix(in srgb,var(--accent) 9%,transparent),transparent 30rem),var(--bg);
color:var(--fg);font:15px/1.55 system-ui,-apple-system,"Segoe UI",Roboto,"Noto Sans CJK SC",sans-serif;
-webkit-font-smoothing:antialiased}
a{color:var(--accent);text-decoration:none}
a:hover{text-decoration:underline}
header{position:sticky;top:0;z-index:20;border-bottom:1px solid var(--line);
background:color-mix(in srgb,var(--bg) 88%,transparent);backdrop-filter:blur(12px)}
header .header-inner{max-width:1100px;margin:0 auto;padding:.7rem 1rem;display:flex;
align-items:center;gap:.55rem 1rem;flex-wrap:wrap}
header .brand{font-weight:800;font-size:1.05rem;letter-spacing:-.02em}
header .brand a{color:var(--fg)}
header nav{order:3;flex:1 1 100%;display:flex;gap:.2rem;overflow-x:auto;padding:.1rem 0;
scrollbar-width:none}
header nav::-webkit-scrollbar{display:none}
header nav a{white-space:nowrap;padding:.32rem .65rem;border-radius:999px;font-size:.9rem;
color:var(--mut);font-weight:500}
header nav a:hover{background:var(--card);color:var(--fg);text-decoration:none}
header .lang{margin-left:auto;display:flex;gap:.35rem;font-size:.82rem}
header .lang a{padding:.18rem .5rem;border:1px solid var(--line);border-radius:999px;
color:var(--mut);background:var(--card)}
header .lang a:hover{color:var(--accent);border-color:var(--accent);text-decoration:none}
main{max-width:1100px;margin:0 auto;padding:1.25rem 1rem 2.5rem}
h1{font-size:1.45rem;line-height:1.25;margin:.2rem 0 1rem;letter-spacing:-.02em}
h2{font-size:1.05rem;margin:1.6rem 0 .6rem;letter-spacing:-.01em}
p{margin:.4rem 0}
.muted{color:var(--mut)}
.mono,code{font-family:ui-monospace,SFMono-Regular,Menlo,Consolas,monospace;font-size:.88em}
code{background:var(--line);padding:.05rem .3rem;border-radius:5px;word-break:break-word}
table{width:100%;border-collapse:separate;border-spacing:0;background:var(--card);
border:1px solid var(--line);border-radius:var(--radius);overflow:hidden;box-shadow:var(--shadow)}
th,td{padding:.62rem .7rem;border-bottom:1px solid var(--line);text-align:left;vertical-align:top}
th{font-size:.78rem;text-transform:uppercase;letter-spacing:.04em;color:var(--mut);
background:color-mix(in srgb,var(--mut) 6%,var(--card));font-weight:700}
tr:last-child td{border-bottom:none}
tbody tr:hover{background:color-mix(in srgb,var(--accent) 4%,transparent)}
.badge{display:inline-flex;align-items:center;padding:.12rem .5rem;border-radius:999px;
font-size:.76rem;font-weight:600;border:1px solid var(--line);white-space:nowrap;background:var(--card)}
.badge.ok{color:var(--ok);border-color:color-mix(in srgb,var(--ok) 45%,var(--line));
background:color-mix(in srgb,var(--ok) 10%,var(--card))}
.badge.warn{color:var(--warn);border-color:color-mix(in srgb,var(--warn) 45%,var(--line));
background:color-mix(in srgb,var(--warn) 10%,var(--card))}
.badge.bad{color:var(--bad);border-color:color-mix(in srgb,var(--bad) 45%,var(--line));
background:color-mix(in srgb,var(--bad) 10%,var(--card))}
.card{background:var(--card);border:1px solid var(--line);border-radius:var(--radius);
padding:1rem 1.1rem;box-shadow:var(--shadow)}
.notice{border:1px solid color-mix(in srgb,var(--ok) 35%,var(--line));border-left:4px solid var(--ok);
background:var(--card);padding:.7rem .9rem;border-radius:10px;margin-bottom:1rem}
.error{border:1px solid color-mix(in srgb,var(--bad) 35%,var(--line));border-left:4px solid var(--bad);
background:var(--card);padding:.7rem .9rem;border-radius:10px;margin-bottom:1rem;color:var(--bad)}
form.grid{display:grid;grid-template-columns:180px 1fr;gap:.55rem .9rem;align-items:start}
form.grid label{padding-top:.45rem;color:var(--mut)}
input[type=text],input[type=file],textarea,select{width:100%;padding:.52rem .65rem;
border:1px solid var(--line);border-radius:9px;background:var(--card);color:var(--fg);font:inherit;
outline:none;transition:border-color .15s,box-shadow .15s}
input[type=text]:focus,textarea:focus,select:focus{border-color:var(--accent);
box-shadow:0 0 0 3px color-mix(in srgb,var(--accent) 18%,transparent)}
input[type=checkbox]{width:auto;vertical-align:middle;accent-color:var(--accent)}
textarea{min-height:7rem;resize:vertical}
.actions{margin-top:1rem;display:flex;gap:.7rem;align-items:center;flex-wrap:wrap}
.toolbar{display:flex;gap:.6rem;align-items:center;flex-wrap:wrap;margin:.5rem 0}
label.check{grid-column:1/-1;display:flex;gap:.45rem;align-items:center;padding:.15rem 0}
label.check input{width:auto}
.inline-form{display:inline}
.link-button{background:none;border:none;padding:0;color:var(--accent);cursor:pointer;
font:inherit;text-decoration:underline}
button{font:inherit;font-weight:600;padding:.5rem .95rem;border-radius:9px;border:none;
background:linear-gradient(180deg,var(--accent),var(--accent2));color:#fff;cursor:pointer;
box-shadow:0 2px 6px color-mix(in srgb,var(--accent) 25%,transparent);transition:filter .15s,transform .15s}
button:hover:not(:disabled){filter:brightness(1.06);transform:translateY(-1px)}
button.secondary{background:var(--card);color:var(--fg);border:1px solid var(--line);box-shadow:none}
button.secondary:hover{color:var(--accent);border-color:var(--accent)}
button:disabled{opacity:.45;cursor:not-allowed}
.kv{display:grid;grid-template-columns:max-content 1fr;gap:.3rem .8rem;margin:.3rem 0}
.kv dt{color:var(--mut)}
.kv dd{margin:0;word-break:break-word}
.muted.small{font-size:.85rem}
ul.files{list-style:none;padding:0;margin:.4rem 0}
ul.files li{padding:.25rem 0}
ul.issues{list-style:none;padding:0;margin:0;background:var(--card);border:1px solid var(--line);
border-radius:var(--radius);padding:.2rem .85rem}
ul.issues li{padding:.4rem 0;border-bottom:1px solid var(--line)}
ul.issues li:last-child{border-bottom:none}
ul.issues .detail{color:var(--mut);font-size:.9rem;margin-left:1.1rem}
ul.issues .hint{color:var(--accent);font-size:.9rem;margin-left:1.1rem}
pre.log{background:var(--code);color:var(--code-fg);padding:1rem;border-radius:12px;overflow:auto;
max-height:62vh;white-space:pre-wrap;word-break:break-word;border:1px solid #1e293b;
font:12.5px/1.55 ui-monospace,SFMono-Regular,Menlo,Consolas,monospace;
box-shadow:inset 0 1px 0 rgba(255,255,255,.04)}
pre.diff{background:var(--code);color:var(--code-fg);padding:.9rem;border-radius:12px;overflow:auto;
max-height:50vh;font-size:.82rem;line-height:1.5;border:1px solid #1e293b}
.job-status{display:flex;align-items:center;gap:.55rem}
.spinner{width:14px;height:14px;border:2px solid color-mix(in srgb,var(--accent) 30%,transparent);
border-top-color:var(--accent);border-radius:50%;display:inline-block;flex:none;
animation:spin .9s linear infinite}
@keyframes spin{to{transform:rotate(360deg)}}
.progress{height:6px;border-radius:999px;background:var(--line);overflow:hidden;margin-top:.65rem}
.progress span{display:block;height:100%;width:35%;border-radius:999px;
background:linear-gradient(90deg,var(--accent),#22d3ee);animation:slide 1.2s ease-in-out infinite}
@keyframes slide{0%{transform:translateX(-100%)}100%{transform:translateX(300%)}}
@media (max-width:720px){
  header .header-inner{padding:.6rem .75rem}
  header .brand{font-size:.98rem}
  main{padding:1rem .75rem 2rem}
  h1{font-size:1.25rem}
  form.grid{grid-template-columns:1fr}
  form.grid label{padding-top:0}
  .card{padding:.85rem}
  th,td{padding:.5rem .45rem;font-size:.86rem}
  table{display:block;overflow-x:auto;-webkit-overflow-scrolling:touch}
  pre.log{max-height:55vh;padding:.8rem}
}
)CSS";

string sev_class(Severity s) {
  switch (s) {
    case Severity::Block: return "bad";
    case Severity::Warn: return "warn";
    default: return "ok";
  }
}

string sev_label(Severity s) {
  switch (s) {
    case Severity::Block: return tr("web.sev_block");
    case Severity::Warn: return tr("web.sev_warn");
    default: return tr("web.sev_ok");
  }
}

string issues_html(const vector<Issue>& issues, bool include_ok) {
  std::ostringstream os;
  os << "<ul class=\"issues\">";
  bool any = false;
  for (const auto& i : issues) {
    if (i.sev == Severity::Ok && !include_ok) continue;
    any = true;
    os << "<li><span class=\"badge " << sev_class(i.sev) << "\">" << html_escape(sev_label(i.sev))
       << "</span> " << html_escape(i.msg);
    if (!i.detail.empty() && i.detail != i.msg) {
      os << "<div class=\"detail\">" << html_escape(i.detail) << "</div>";
    }
    const std::string hint = issue_suggestion(i);
    if (!hint.empty()) {
      os << "<div class=\"hint\">" << html_escape(trf("issue.suggestion", hint)) << "</div>";
    }
    os << "</li>";
  }
  if (!any) os << "<li class=\"muted\">" << html_escape(tr("common.none")) << "</li>";
  os << "</ul>";
  return os.str();
}

string shell(const string& title, const string& body) {
  std::ostringstream os;
  std::string html_lang = language_code();
  if (html_lang == "en-US") html_lang = "en";
  os << "<!doctype html><html lang=\"" << html_escape(html_lang)
     << "\"><head><meta charset=\"utf-8\">"
     << "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">"
     << "<title>" << html_escape(title) << " · " << html_escape(tr("app.title")) << "</title>"
     << "<style>" << kStyle << "</style></head><body>";
  os << "<header><div class=\"header-inner\"><span class=\"brand\"><a href=\"/\">"
     << html_escape(tr("app.title")) << "</a></span><span class=\"lang\">";
  for (const std::string& code : supported_languages()) {
    if (code == "auto") continue;
    const std::string label = language_label(code);
    os << "<a href=\"/language/" << html_escape(code)
       << "\" onclick=\"this.href='/language/" << html_escape(code)
       << "?next='+encodeURIComponent(location.pathname+location.search)\">"
       << html_escape(label) << "</a>";
  }
  os << "</span><nav>"
     << "<a href=\"/\">" << html_escape(tr("web.nav_home")) << "</a>"
     << "<a href=\"/sources\">" << html_escape(tr("web.nav_sources")) << "</a>"
     << "<a href=\"/upload\">" << html_escape(tr("web.nav_upload")) << "</a>"
     << "<a href=\"/checks\">" << html_escape(tr("web.nav_checks")) << "</a>"
     << "<a href=\"/preflight\">" << html_escape(tr("web.nav_preflight")) << "</a>"
     << "<a href=\"/verify\">" << html_escape(tr("web.nav_verify")) << "</a>"
     << "<a href=\"/repo\">" << html_escape(tr("web.nav_repo")) << "</a>"
     << "<a href=\"/new\">" << html_escape(tr("web.nav_new")) << "</a>"
     << "<a href=\"/jobs\">" << html_escape(tr("web.nav_jobs")) << "</a>"
     << "<a href=\"/settings\">" << html_escape(tr("web.nav_settings")) << "</a>"
     << "</nav></div></header>";
  os << "<main>" << body << "</main></body></html>";
  return os.str();
}

string banner(const string& notice, const string& error) {
  std::ostringstream os;
  if (!error.empty()) os << "<div class=\"error\">" << html_escape(error) << "</div>";
  if (!notice.empty()) os << "<div class=\"notice\">" << html_escape(notice) << "</div>";
  return os.str();
}

string form_fields(const FormFields& f, bool editing) {
  auto field = [](const char* label_key, const char* name, const string& value,
                  bool textarea = false) {
    std::ostringstream os;
    os << "<label for=\"" << name << "\">" << html_escape(tr(label_key)) << "</label>";
    if (textarea) {
      os << "<textarea id=\"" << name << "\" name=\"" << name << "\">"
         << html_escape(value) << "</textarea>";
    } else {
      os << "<input type=\"text\" id=\"" << name << "\" name=\"" << name << "\" value=\""
         << html_escape(value) << "\">";
    }
    return os.str();
  };
  std::ostringstream os;
  os << "<div class=\"grid\">";
  os << field("web.field_name", "name", f.name);
  os << field("web.field_summary", "summary", f.summary);
  os << field("web.field_description", "description", f.description, true);
  os << field("web.field_license", "license", f.license);
  os << field("web.field_categories", "categories", f.categories);
  os << field("web.field_source_code", "source_code", f.source_code);
  os << field("web.field_issue_tracker", "issue_tracker", f.issue_tracker);
  os << field("web.field_website", "website", f.website);
  os << field("web.field_author", "author_name", f.author_name);
  os << "</div>";
  os << "<p class=\"muted\">" << html_escape(tr("web.categories_hint")) << "</p>";
  os << "<p class=\"muted\">" << html_escape(tr("web.save_rewrite_hint")) << "</p>";
  if (!editing) {
    os << "<p class=\"muted\">" << html_escape(tr("web.new_hint")) << "</p>";
  }
  return os.str();
}

string app_table(const vector<AppRow>& apps) {
  if (apps.empty()) {
    return "<p class=\"muted\">" + html_escape(tr("web.no_incoming")) + "</p>";
  }
  std::ostringstream os;
  os << "<table><thead><tr><th>" << html_escape(tr("web.app"))
     << "</th><th>" << html_escape(tr("web.version"))
     << "</th><th>" << html_escape(tr("web.status"))
     << "</th><th>" << html_escape(tr("web.size"))
     << "</th><th>" << html_escape(tr("web.metadata"))
     << "</th><th>" << html_escape(tr("web.actions")) << "</th></tr></thead><tbody>";
  for (const auto& a : apps) {
    string id = url_encode(a.appid);
    os << "<tr><td><div class=\"mono\">" << html_escape(a.appid) << "</div>";
    if (!a.name.empty()) os << "<div class=\"muted\">" << html_escape(a.name) << "</div>";
    os << "</td><td>" << html_escape(a.version_name.empty() ? "?" : a.version_name)
       << " <span class=\"muted mono\">(" << a.version_code << ")</span></td><td>"
       << html_escape(a.status) << "</td><td class=\"mono\">" << html_escape(a.apk_size)
       << "</td><td>";
    if (a.has_metadata) {
      os << "<span class=\"badge ok\">" << html_escape(tr("web.meta_yes")) << "</span>";
    } else {
      os << "<span class=\"badge warn\">" << html_escape(tr("web.meta_no")) << "</span>";
    }
    os << "</td><td>";
    if (a.has_metadata) {
      os << "<a href=\"/app/" << id << "\">" << html_escape(tr("web.edit")) << "</a>";
    } else {
      os << "<a href=\"/new?appid=" << id << "\">" << html_escape(tr("web.create")) << "</a>";
    }
    if (a.apk_ok) {
      os << " · <a href=\"/preview/" << id << "\">" << html_escape(tr("web.preview"))
         << "</a>";
    }
    os << "</td></tr>";
  }
  os << "</tbody></table>";
  return os.str();
}

}  // namespace

string page_home(const HomeView& view) {
  std::ostringstream body;
  body << banner(view.notice, view.error);
  body << "<h1>" << html_escape(tr("web.title")) << "</h1>";
  body << "<div class=\"card\"><dl class=\"kv\"><dt>" << html_escape(tr("web.repo"))
       << "</dt><dd class=\"mono\">" << html_escape(view.repo_name)
       << "</dd><dt>" << html_escape(tr("web.artifacts"))
       << "</dt><dd class=\"mono\">" << html_escape(view.artifacts)
       << "</dd></dl><div class=\"actions\"><a href=\"/?rescan=1\">"
       << html_escape(tr("web.rescan")) << "</a></div></div>";

  body << "<h2>" << html_escape(tr("web.incoming")) << "</h2>";
  body << app_table(view.apps);

  body << "<h2>" << html_escape(tr("web.published")) << "</h2>";
  if (view.published.empty()) {
    body << "<p class=\"muted\">" << html_escape(tr("web.no_published")) << "</p>";
  } else {
    body << "<table><thead><tr><th>" << html_escape(tr("web.app"))
         << "</th><th>" << html_escape(tr("web.latest"))
         << "</th><th>" << html_escape(tr("web.versions"))
         << "</th><th>" << html_escape(tr("web.signer")) << "</th></tr></thead><tbody>";
    for (const auto& p : view.published) {
      body << "<tr><td><div class=\"mono\">" << html_escape(p.appid) << "</div>";
      if (!p.name.empty()) body << "<div class=\"muted\">" << html_escape(p.name) << "</div>";
      body << "</td><td class=\"mono\">" << p.latest_version_code << "</td><td>"
           << p.versions << "</td><td class=\"mono\">" << html_escape(p.signer)
           << "</td></tr>";
    }
    body << "</tbody></table>";
  }
  return shell(tr("web.title"), body.str());
}

string page_new(const NewView& view) {
  std::ostringstream body;
  body << "<h1>" << html_escape(tr("web.new_title")) << "</h1>";
  for (const auto& e : view.errors) body << "<div class=\"error\">" << html_escape(e) << "</div>";

  if (view.chooser) {
    body << "<p class=\"muted\">" << html_escape(tr("web.pick_hint")) << "</p>";
    if (view.choices.empty()) {
      body << "<p class=\"muted\">" << html_escape(tr("web.no_incoming")) << "</p>";
    } else {
      body << "<table><thead><tr><th>" << html_escape(tr("web.app"))
           << "</th><th>" << html_escape(tr("web.version"))
           << "</th><th>" << html_escape(tr("web.size"))
           << "</th><th>" << html_escape(tr("web.metadata"))
           << "</th><th></th></tr></thead><tbody>";
      for (const auto& a : view.choices) {
        body << "<tr><td><div class=\"mono\">" << html_escape(a.appid) << "</div>";
        if (!a.name.empty()) body << "<div class=\"muted\">" << html_escape(a.name) << "</div>";
        body << "</td><td>" << html_escape(a.version_name) << " <span class=\"muted mono\">("
             << a.version_code << ")</span></td><td class=\"mono\">" << html_escape(a.apk_size)
             << "</td><td>";
        body << (a.has_metadata ? "<span class=\"badge ok\">" + html_escape(tr("web.meta_yes")) +
                                      "</span>"
                                : "<span class=\"badge warn\">" +
                                      html_escape(tr("web.meta_no")) + "</span>");
        body << "</td><td>";
        if (a.has_metadata) {
          body << "<a href=\"/app/" << url_encode(a.appid) << "\">"
               << html_escape(tr("web.edit")) << "</a>";
        } else {
          body << "<a href=\"/new?appid=" << url_encode(a.appid) << "\">"
               << html_escape(tr("web.create")) << "</a>";
        }
        body << "</td></tr>";
      }
      body << "</tbody></table>";
    }
    return shell(tr("web.new_title"), body.str());
  }

  body << "<div class=\"card\"><dl class=\"kv\"><dt>" << html_escape(tr("web.app"))
       << "</dt><dd class=\"mono\">" << html_escape(view.appid)
       << "</dd><dt>" << html_escape(tr("web.version"))
       << "</dt><dd class=\"mono\">" << html_escape(view.version_name) << " ("
       << view.version_code << ")</dd></dl></div>";
  body << "<form method=\"post\" action=\"/new\">";
  body << "<input type=\"hidden\" name=\"appid\" value=\"" << html_escape(view.appid) << "\">";
  body << form_fields(view.fields, false);
  body << "<div class=\"actions\"><button type=\"submit\">" << html_escape(tr("web.save"))
       << "</button><a href=\"/\">" << html_escape(tr("common.cancel")) << "</a></div>";
  body << "</form>";
  return shell(tr("web.new_title"), body.str());
}

string page_app(const AppView& view) {
  std::ostringstream body;
  body << banner(view.notice, view.error);
  body << "<h1 class=\"mono\">" << html_escape(view.appid) << "</h1>";
  for (const auto& e : view.errors) body << "<div class=\"error\">" << html_escape(e) << "</div>";

  body << "<form method=\"post\" action=\"/app/" << url_encode(view.appid) << "\">";
  body << form_fields(view.fields, true);
  body << "<div class=\"actions\"><button type=\"submit\">" << html_escape(tr("web.save"))
       << "</button><a href=\"/\">" << html_escape(tr("common.back")) << "</a></div>";
  body << "</form>";

  body << "<h2>" << html_escape(tr("web.versions_incoming")) << "</h2>";
  if (view.versions.empty()) {
    body << "<p class=\"muted\">" << html_escape(tr("web.no_versions")) << "</p>";
  } else {
    body << "<table><thead><tr><th>" << html_escape(tr("web.version"))
         << "</th><th>" << html_escape(tr("web.size"))
         << "</th><th>" << html_escape(tr("web.signer"))
         << "</th><th>" << html_escape(tr("web.status"))
         << "</th><th></th></tr></thead><tbody>";
    for (const auto& v : view.versions) {
      body << "<tr><td class=\"mono\">" << v.version_code;
      if (!v.version_name.empty()) body << " <span class=\"muted\">" << html_escape(v.version_name)
                                        << "</span>";
      body << "</td><td class=\"mono\">" << html_escape(v.size)
           << "</td><td class=\"mono\">" << html_escape(v.signer) << "</td><td>";
      if (v.published) {
        body << "<span class=\"badge ok\">" << html_escape(tr("web.published_badge"))
             << "</span>";
      } else {
        body << "<span class=\"badge warn\">" << html_escape(tr("web.pending")) << "</span>";
      }
      body << "</td><td><a href=\"/preview/" << url_encode(view.appid) << "\">"
           << html_escape(tr("web.preview")) << "</a></td></tr>";
    }
    body << "</tbody></table>";
  }

  if (!view.published_versions.empty()) {
    body << "<h2>" << html_escape(tr("web.versions_published")) << "</h2>";
    body << "<table><thead><tr><th>" << html_escape(tr("web.version"))
         << "</th><th>" << html_escape(tr("web.size"))
         << "</th><th>" << html_escape(tr("web.signer")) << "</th></tr></thead><tbody>";
    for (const auto& v : view.published_versions) {
      body << "<tr><td class=\"mono\">" << v.version_code;
      if (!v.version_name.empty()) body << " <span class=\"muted\">" << html_escape(v.version_name)
                                        << "</span>";
      body << "</td><td class=\"mono\">" << html_escape(v.size)
           << "</td><td class=\"mono\">" << html_escape(v.signer) << "</td></tr>";
    }
    body << "</tbody></table>";
  }
  return shell(view.appid, body.str());
}

string page_preview(const PreviewView& view) {
  std::ostringstream body;
  body << banner(view.notice, view.error);
  body << "<h1>" << html_escape(tr("web.preview_title")) << " <span class=\"mono\">"
       << html_escape(view.id) << "</span></h1>";
  if (!view.back_url.empty()) {
    body << "<p><a href=\"" << html_escape(view.back_url) << "\">"
         << html_escape(view.back_label) << "</a></p>";
  }
  body << "<p><a href=\"/app/" << url_encode(view.id) << "\">"
       << html_escape(tr("web.edit")) << "</a></p>";
  body << "<p class=\"muted\">" << html_escape(tr("publish.full_repo_note")) << "</p>";

  body << "<div class=\"card\"><table><thead><tr><th>" << html_escape(tr("web.app"))
       << "</th><th>" << html_escape(tr("web.version"))
       << "</th><th>" << html_escape(tr("web.size"))
       << "</th><th>" << html_escape(tr("web.file")) << "</th></tr></thead><tbody>";
  for (const auto& a : view.apks) {
    body << "<tr><td class=\"mono\">" << html_escape(a.appid) << "</td><td class=\"mono\">"
         << a.version_code;
    if (!a.version_name.empty()) body << " <span class=\"muted\">" << html_escape(a.version_name)
                                      << "</span>";
    body << "</td><td class=\"mono\">" << html_escape(a.size)
         << "</td><td class=\"mono\">" << html_escape(a.apk_path) << "</td></tr>";
  }
  body << "</tbody></table></div>";

  if (!view.warnings.empty()) {
    body << "<div class=\"notice\"><strong>" << html_escape(tr("web.preview.warnings"))
         << "</strong><ul>";
    for (const auto& w : view.warnings) body << "<li>" << html_escape(w) << "</li>";
    body << "</ul></div>";
  }

  body << "<div class=\"actions\">";
  if (view.blocked) {
    body << "<span class=\"badge bad\">" << html_escape(tr("web.blocked_hint")) << "</span>";
  } else {
    body << "<form method=\"post\" action=\"/publish\">";
    body << "<input type=\"hidden\" name=\"preview_id\" value=\""
         << html_escape(view.preview_id) << "\">";
    body << "<div class=\"grid\">";
    if (view.needs_ack) {
      body << "<label class=\"check\"><input type=\"checkbox\" name=\"ack\" value=\"1\">"
           << html_escape(tr("web.preview.ack")) << "</label>";
    }
    if (view.replace) {
      if (view.allow_replace) {
        body << "<label for=\"typed\">" << html_escape(tr("web.preview.typed_label"))
             << "</label><input type=\"text\" id=\"typed\" name=\"typed\" autocomplete=\"off\" "
             << "placeholder=\"" << html_escape(view.confirm_text) << "\">";
      } else {
        body << "<p class=\"muted\">" << html_escape(tr("web.preview.replace_disabled"))
             << "</p>";
      }
    }
    body << "</div>";
    if (!view.replace || view.allow_replace) {
      body << "<div class=\"actions\"><button type=\"submit\">"
           << html_escape(tr("web.publish_now")) << "</button></div>";
    }
    body << "</form>";
  }
  body << "<span class=\"muted\">"
       << html_escape(trf("cli.issues", view.blocks, view.warns, view.oks)) << "</span></div>";

  body << "<h2>" << html_escape(tr("ui.tab_checks")) << "</h2>";
  body << issues_html(view.issues, true);
  body << "<h2>" << html_escape(tr("preflight.title")) << "</h2>";
  body << issues_html(view.preflight, true);

  body << "<h2>" << html_escape(tr("diff.title")) << "</h2>";
  body << "<pre class=\"diff\">" << html_escape(view.diff) << "</pre>";

  body << "<h2>" << html_escape(tr("cli.plan")) << "</h2><pre class=\"diff\">";
  for (const auto& line : view.plan) body << html_escape(line) << "\n";
  body << "</pre>";
  return shell(tr("web.preview_title"), body.str());
}

string page_job(const JobView& view) {
  std::ostringstream body;
  body << "<h1>" << html_escape(tr("web.job_title")) << " <span class=\"mono\">"
       << html_escape(view.id) << "</span></h1>";
  if (view.running) {
    body << "<div class=\"notice job-status\" id=\"job-status\" data-running=\"1\">"
         << "<span class=\"spinner\"></span><span>" << html_escape(tr("web.job_running"))
         << "</span></div><div class=\"progress\"><span></span></div>";
  } else if (view.ok) {
    body << "<div class=\"notice\">" << html_escape(tr("web.job_done")) << "</div>";
  } else {
    body << "<div class=\"error\">" << html_escape(view.error.empty() ? tr("web.job_failed")
                                                                    : view.error)
         << "</div>";
    if (view.rolled_back) {
      body << "<div class=\"error\">" << html_escape(tr("publish.rolled_back")) << "</div>";
    }
  }
  body << "<div class=\"card\"><dl class=\"kv\"><dt>" << html_escape(tr("web.job_kind"))
       << "</dt><dd class=\"mono\">" << html_escape(view.kind) << "</dd>";
  if (!view.appid.empty()) {
    body << "<dt>" << html_escape(tr("web.app")) << "</dt><dd class=\"mono\">"
         << html_escape(view.appid) << "</dd>";
  }
  if (!view.upload_id.empty()) {
    body << "<dt>" << html_escape(tr("web.upload")) << "</dt><dd><a href=\"/upload/"
         << url_encode(view.upload_id) << "\" class=\"mono\">" << html_escape(view.upload_id)
         << "</a></dd>";
  }
  body << "</dl></div>";
  body << "<p><a href=\"/\">" << html_escape(tr("web.nav_home")) << "</a> · <a href=\"/jobs\">"
       << html_escape(tr("web.nav_jobs")) << "</a></p>";
  if (!view.verify.empty()) {
    body << "<h2>" << html_escape(tr("verify.title")) << "</h2>";
    body << issues_html(view.verify, true);
  }
  body << "<h2>" << html_escape(tr("ui.log")) << "</h2>";
  body << "<pre class=\"log\" id=\"job-log\">" << html_escape(view.log) << "</pre>";
  if (view.running) {
    body << "<script>(()=>{const id=\"" << html_escape(view.id)
         << "\";const logEl=document.getElementById('job-log');"
         << "logEl.scrollTop=logEl.scrollHeight;"
         << "async function poll(){try{const url='/api/v1/jobs/'+encodeURIComponent(id)"
         << "+'?lang='+encodeURIComponent(document.documentElement.lang);"
         << "const res=await fetch(url,{headers:{'Accept':'application/json'},cache:'no-store'});"
         << "if(!res.ok)throw new Error('HTTP '+res.status);const data=await res.json();"
         << "if(typeof data.log==='string'&&logEl.textContent!==data.log){"
         << "const stick=logEl.scrollHeight-logEl.scrollTop-logEl.clientHeight<48;"
         << "logEl.textContent=data.log;if(stick)logEl.scrollTop=logEl.scrollHeight;}"
         << "if(data.state!=='running'){location.reload();return;}}catch(e){}"
         << "setTimeout(poll,1000);}setTimeout(poll,700);})();</script>";
  }
  return shell(tr("web.job_title"), body.str());
}

namespace {

string iso_utc(long long t) {
  if (t <= 0) return {};
  std::time_t tt = static_cast<std::time_t>(t);
  std::tm tm{};
  gmtime_r(&tt, &tm);
  char buf[32];
  std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S UTC", &tm);
  return buf;
}

string tr_status(const string& status) {
  if (status == "uploaded") return tr("web.upload_status_uploaded");
  if (status == "scanning") return tr("web.upload_status_scanning");
  if (status == "ready") return tr("web.upload_status_ready");
  if (status == "failed") return tr("web.upload_status_failed");
  if (status == "published") return tr("web.upload_status_published");
  return status;
}

string select_field(const char* label_key, const char* name, const string& value,
                    const std::vector<std::string>& options) {
  std::ostringstream os;
  os << "<label for=\"" << name << "\">" << html_escape(tr(label_key)) << "</label>"
     << "<select id=\"" << name << "\" name=\"" << name << "\">";
  for (const auto& opt : options) {
    os << "<option value=\"" << html_escape(opt) << "\""
       << (opt == value ? " selected" : "") << ">" << html_escape(opt) << "</option>";
  }
  os << "</select>";
  return os.str();
}

string checked_box(const char* label_key, const char* name, bool checked) {
  std::ostringstream os;
  os << "<label class=\"check\"><input type=\"checkbox\" name=\"" << name << "\" value=\"1\""
     << (checked ? " checked" : "") << ">" << html_escape(tr(label_key)) << "</label>";
  return os.str();
}

string text_field(const char* label_key, const char* name, const string& value) {
  std::ostringstream os;
  os << "<label for=\"" << name << "\">" << html_escape(tr(label_key)) << "</label>"
     << "<input type=\"text\" id=\"" << name << "\" name=\"" << name << "\" value=\""
     << html_escape(value) << "\">";
  return os.str();
}

}  // namespace

string page_sources(const SourcesView& view) {
  std::ostringstream body;
  body << banner(view.notice, view.error);
  body << "<h1>" << html_escape(tr("web.nav_sources")) << "</h1>";
  body << "<p class=\"muted\">" << html_escape(trf("sources.dir", view.artifacts)) << "</p>";
  if (view.rows.empty()) {
    body << "<p class=\"muted\">" << html_escape(tr("web.no_incoming")) << "</p>";
    return shell(tr("web.nav_sources"), body.str());
  }
  body << "<form method=\"post\" action=\"/preview\">";
  body << "<div class=\"toolbar\"><button type=\"button\" class=\"secondary\" "
       << "onclick=\"document.querySelectorAll('input[name=sel]').forEach(c=>c.checked=true)\">"
       << html_escape(tr("web.select_all")) << "</button>"
       << "<button type=\"button\" class=\"secondary\" "
       << "onclick=\"document.querySelectorAll('input[name=sel]').forEach(c=>c.checked=false)\">"
       << html_escape(tr("web.select_none")) << "</button>"
       << "<button type=\"submit\">" << html_escape(tr("web.preview_selected")) << "</button></div>";
  body << "<table><thead><tr><th></th><th>" << html_escape(tr("web.app"))
       << "</th><th>" << html_escape(tr("web.version"))
       << "</th><th>" << html_escape(tr("web.status"))
       << "</th><th>" << html_escape(tr("web.size"))
       << "</th><th>" << html_escape(tr("web.signer"))
       << "</th><th>" << html_escape(tr("web.metadata"))
       << "</th><th>" << html_escape(tr("web.actions")) << "</th></tr></thead><tbody>";
  for (const auto& r : view.rows) {
    string id = url_encode(r.appid);
    body << "<tr><td><input type=\"checkbox\" name=\"sel\" value=\"" << html_escape(r.key)
         << "\" checked></td><td><div class=\"mono\">" << html_escape(r.appid) << "</div>";
    if (!r.name.empty()) body << "<div class=\"muted\">" << html_escape(r.name) << "</div>";
    body << "</td><td>" << html_escape(r.version_name.empty() ? "?" : r.version_name)
         << " <span class=\"muted mono\">(" << r.version_code << ")</span></td><td>"
         << html_escape(r.status) << "</td><td class=\"mono\">" << html_escape(r.size)
         << "</td><td class=\"mono\">" << html_escape(r.signer) << "</td><td>";
    body << (r.has_metadata ? "<span class=\"badge ok\">" + html_escape(tr("web.meta_yes")) +
                                  "</span>"
                            : "<span class=\"badge warn\">" + html_escape(tr("web.meta_no")) +
                                  "</span>");
    body << "</td><td>";
    if (r.has_metadata) {
      body << "<a href=\"/app/" << id << "\">" << html_escape(tr("web.edit")) << "</a>";
    } else {
      body << "<a href=\"/new?appid=" << id << "\">" << html_escape(tr("web.create")) << "</a>";
    }
    if (r.apk_ok) {
      body << " · <a href=\"/preview/" << id << "\">" << html_escape(tr("web.preview")) << "</a>";
    }
    body << "</td></tr>";
    if (!r.error.empty()) {
      body << "<tr><td></td><td colspan=\"7\"><div class=\"error\">"
           << html_escape(r.error) << "</div></td></tr>";
    }
  }
  body << "</tbody></table></form>";
  return shell(tr("web.nav_sources"), body.str());
}

string page_issues(const IssuesPageView& view) {
  std::ostringstream body;
  if (!view.error.empty()) body << "<div class=\"error\">" << html_escape(view.error) << "</div>";
  body << "<h1>" << html_escape(view.title) << "</h1>";
  if (!view.intro.empty()) body << "<p class=\"muted\">" << html_escape(view.intro) << "</p>";
  body << "<p class=\"muted\">"
       << html_escape(trf("cli.issues", view.blocks, view.warns, view.oks)) << "</p>";
  body << issues_html(view.issues, true);
  return shell(view.title, body.str());
}

string page_repo(const RepoView& view) {
  std::ostringstream body;
  if (!view.error.empty()) body << "<div class=\"error\">" << html_escape(view.error) << "</div>";
  body << "<h1>" << html_escape(tr("web.nav_repo")) << "</h1>";
  body << "<div class=\"card\"><dl class=\"kv\"><dt>" << html_escape(tr("web.repo"))
       << "</dt><dd class=\"mono\">" << html_escape(view.repo_name)
       << "</dd><dt>" << html_escape(tr("web.base")) << "</dt><dd class=\"mono\">"
       << html_escape(view.base) << "</dd><dt>" << html_escape(tr("web.artifacts"))
       << "</dt><dd class=\"mono\">" << html_escape(view.artifacts)
       << "</dd></dl><div class=\"actions\"><a href=\"/verify\">"
       << html_escape(tr("web.run_verify")) << "</a></div></div>";
  if (view.apps.empty()) {
    body << "<p class=\"muted\">" << html_escape(tr("web.no_published")) << "</p>";
  } else {
    body << "<table><thead><tr><th>" << html_escape(tr("web.app"))
         << "</th><th>" << html_escape(tr("web.latest"))
         << "</th><th>" << html_escape(tr("web.version"))
         << "</th><th>" << html_escape(tr("web.versions"))
         << "</th><th>" << html_escape(tr("web.signer"))
         << "</th><th>" << html_escape(tr("web.icons")) << "</th></tr></thead><tbody>";
    for (const auto& a : view.apps) {
      body << "<tr><td><div class=\"mono\">" << html_escape(a.appid) << "</div>";
      if (!a.name.empty()) body << "<div class=\"muted\">" << html_escape(a.name) << "</div>";
      body << "</td><td class=\"mono\">" << a.latest_version_code
           << "</td><td class=\"muted\">" << html_escape(a.latest_version_name)
           << "</td><td>" << a.versions << "</td><td class=\"mono\">"
           << html_escape(a.signer) << "</td><td>" << a.icons << "</td></tr>";
    }
    body << "</tbody></table>";
  }
  return shell(tr("web.nav_repo"), body.str());
}

string page_uploads(const UploadsView& view) {
  std::ostringstream body;
  body << banner(view.notice, view.error);
  body << "<h1>" << html_escape(tr("web.upload_title")) << "</h1>";
  body << "<div class=\"card\"><form method=\"post\" action=\"/upload\" "
       << "enctype=\"multipart/form-data\">";
  body << "<p><label for=\"files\">" << html_escape(tr("web.upload_pick")) << "</label>"
       << "<input type=\"file\" id=\"files\" name=\"files\" accept=\".apk\" multiple></p>";
  body << "<p class=\"muted\">"
       << html_escape(trf("web.upload_limits", view.max_upload_mb, view.max_upload_files))
       << "</p>";
  body << "<div class=\"actions\"><button type=\"submit\">"
       << html_escape(tr("web.upload_button")) << "</button></div>";
  body << "</form></div>";
  body << "<p class=\"muted\">" << html_escape(tr("web.upload_hint")) << "</p>";
  body << "<h2>" << html_escape(tr("web.upload_recent")) << "</h2>";
  if (view.uploads.empty()) {
    body << "<p class=\"muted\">" << html_escape(tr("web.upload_none")) << "</p>";
  } else {
    body << "<table><thead><tr><th>" << html_escape(tr("web.upload_id"))
         << "</th><th>" << html_escape(tr("web.created"))
         << "</th><th>" << html_escape(tr("web.status"))
         << "</th><th>" << html_escape(tr("web.files"))
         << "</th><th>" << html_escape(tr("web.apps"))
         << "</th><th>" << html_escape(tr("web.size")) << "</th></tr></thead><tbody>";
    for (const auto& u : view.uploads) {
      body << "<tr><td><a class=\"mono\" href=\"/upload/" << url_encode(u.id) << "\">"
           << html_escape(u.id) << "</a>";
      if (!u.error.empty()) {
        body << "<div class=\"error\">" << html_escape(u.error) << "</div>";
      }
      body << "</td><td class=\"mono\">" << html_escape(u.created) << "</td><td>"
           << html_escape(tr_status(u.status)) << "</td><td>" << u.files << "</td><td>"
           << u.apks << "</td><td class=\"mono\">" << human_size(u.bytes)
           << "</td></tr>";
    }
    body << "</tbody></table>";
  }
  return shell(tr("web.upload_title"), body.str());
}

string page_upload(const UploadDetailView& view) {
  std::ostringstream body;
  body << banner(view.notice, view.error);
  body << "<h1>" << html_escape(tr("web.upload_title")) << " <span class=\"mono\">"
       << html_escape(view.id) << "</span></h1>";
  body << "<div class=\"card\"><dl class=\"kv\"><dt>" << html_escape(tr("web.status"))
       << "</dt><dd>" << html_escape(tr_status(view.status))
       << "</dd><dt>" << html_escape(tr("web.size")) << "</dt><dd class=\"mono\">"
       << human_size(view.bytes) << "</dd></dl></div>";
  if (view.status == "scanning" || view.status == "uploaded") {
    body << "<div class=\"notice job-status\"><span class=\"spinner\"></span><span>"
         << html_escape(tr("web.upload_scanning")) << "</span></div>"
         << "<div class=\"progress\"><span></span></div>";
    body << "<script>(()=>{const id=\"" << html_escape(view.id)
         << "\";async function poll(){try{const url='/api/v1/uploads/'+encodeURIComponent(id)"
         << "+'?lang='+encodeURIComponent(document.documentElement.lang);"
         << "const res=await fetch(url,{headers:{'Accept':'application/json'},cache:'no-store'});"
         << "if(res.ok){const data=await res.json();"
         << "if(data.status&&data.status!=='scanning'&&data.status!=='uploaded'){"
         << "location.reload();return;}}}catch(e){}setTimeout(poll,1000);}"
         << "setTimeout(poll,700);})();</script>";
  }
  if (!view.files.empty()) {
    body << "<h2>" << html_escape(tr("web.files")) << "</h2><ul class=\"files\">";
    for (const auto& f : view.files) {
      body << "<li><span class=\"mono\">" << html_escape(f.name) << "</span> <span "
           << "class=\"muted\">" << html_escape(f.size) << "</span>";
      if (!f.appid.empty()) {
        body << " — <span class=\"mono\">" << html_escape(f.appid) << "</span> ("
             << f.version_code << ")";
      }
      if (!f.error.empty()) {
        body << " <span class=\"badge bad\">" << html_escape(f.error) << "</span>";
      }
      body << "</li>";
    }
    body << "</ul>";
  }
  if (view.status == "ready" || view.status == "published") {
    if (view.apks.empty()) {
      body << "<p class=\"muted\">" << html_escape(tr("web.no_apks_title")) << "</p>";
    } else {
      body << "<h2>" << html_escape(tr("web.incoming")) << "</h2>";
      body << "<form method=\"post\" action=\"/preview\">";
      body << "<input type=\"hidden\" name=\"upload_id\" value=\"" << html_escape(view.id)
           << "\">";
      body << "<div class=\"toolbar\"><button type=\"button\" class=\"secondary\" "
           << "onclick=\"document.querySelectorAll('input[name=sel]').forEach(c=>c.checked=true)\">"
           << html_escape(tr("web.select_all")) << "</button>"
           << "<button type=\"button\" class=\"secondary\" "
           << "onclick=\"document.querySelectorAll('input[name=sel]').forEach(c=>c.checked=false)\">"
           << html_escape(tr("web.select_none")) << "</button>"
           << "<button type=\"submit\">" << html_escape(tr("web.preview_selected"))
           << "</button></div>";
      body << "<table><thead><tr><th></th><th>" << html_escape(tr("web.app"))
           << "</th><th>" << html_escape(tr("web.version"))
           << "</th><th>" << html_escape(tr("web.size"))
           << "</th><th>" << html_escape(tr("web.signer"))
           << "</th><th>" << html_escape(tr("web.metadata")) << "</th></tr></thead><tbody>";
      for (const auto& a : view.apks) {
        body << "<tr><td><input type=\"checkbox\" name=\"sel\" value=\""
             << html_escape(a.key) << "\" checked></td><td><div class=\"mono\">"
             << html_escape(a.appid) << "</div>";
        if (!a.name.empty()) body << "<div class=\"muted\">" << html_escape(a.name) << "</div>";
        body << "</td><td>" << html_escape(a.version_name.empty() ? "?" : a.version_name)
             << " <span class=\"muted mono\">(" << a.version_code << ")</span></td><td "
             << "class=\"mono\">" << html_escape(a.size) << "</td><td class=\"mono\">"
             << html_escape(a.signer) << "</td><td>";
        if (!a.ok) {
          body << "<span class=\"badge bad\">" << html_escape(a.error) << "</span>";
        } else {
          body << "<span class=\"badge ok\">" << html_escape(tr("web.meta_yes")) << "</span>";
        }
        body << "</td></tr>";
      }
      body << "</tbody></table></form>";
    }
  }
  body << "<p><a href=\"/upload\">" << html_escape(tr("web.nav_upload")) << "</a> · <a href=\"/\">"
       << html_escape(tr("web.nav_home")) << "</a></p>";
  return shell(tr("web.upload_title"), body.str());
}

string page_jobs(const JobsView& view) {
  std::ostringstream body;
  body << "<h1>" << html_escape(tr("web.jobs_title")) << "</h1>";
  if (view.jobs.empty()) {
    body << "<p class=\"muted\">" << html_escape(tr("web.jobs_none")) << "</p>";
  } else {
    body << "<table><thead><tr><th>" << html_escape(tr("web.job_id"))
         << "</th><th>" << html_escape(tr("web.job_kind"))
         << "</th><th>" << html_escape(tr("web.app"))
         << "</th><th>" << html_escape(tr("web.status"))
         << "</th><th>" << html_escape(tr("web.created")) << "</th></tr></thead><tbody>";
    for (const auto& j : view.jobs) {
      body << "<tr><td><a class=\"mono\" href=\"/job/" << url_encode(j.id) << "\">"
           << html_escape(j.id) << "</a></td><td class=\"mono\">" << html_escape(j.kind)
           << "</td><td class=\"mono\">" << html_escape(j.appid) << "</td><td>"
           << html_escape(j.state) << "</td><td class=\"mono\">"
           << html_escape(iso_utc(j.created)) << "</td></tr>";
    }
    body << "</tbody></table>";
  }
  return shell(tr("web.jobs_title"), body.str());
}

string page_settings(const SettingsView& view) {
  std::ostringstream body;
  body << banner(view.notice, view.error);
  if (!view.output.empty()) body << "<pre class=\"log\">" << html_escape(view.output) << "</pre>";
  body << "<h1>" << html_escape(tr("web.settings_title")) << "</h1>";
  body << "<p class=\"muted mono\">" << html_escape(view.config_path) << "</p>";
  body << "<form method=\"post\" action=\"/settings\">";
  body << "<div class=\"grid\">";
  body << text_field("web.settings_artifacts", "artifacts", view.cfg.artifacts.string());
  body << text_field("web.settings_scan_depth", "scan_depth",
                     std::to_string(view.cfg.scan_depth));
  body << text_field("web.settings_repo_name", "repo_name", view.repo_name);
  body << text_field("web.settings_repo_base", "repo_base", view.repo_base);
  body << text_field("web.settings_repo_config", "repo_config", view.repo_config);
  body << text_field("web.settings_repo_metadata", "repo_metadata", view.repo_metadata);
  body << text_field("web.settings_repo_dir", "repo_dir", view.repo_dir);
  body << text_field("web.settings_repo_unsigned", "repo_unsigned", view.repo_unsigned);
  body << text_field("web.settings_repo_index", "repo_index", view.repo_index);
  body << text_field("web.settings_repo_archive", "repo_archive", view.repo_archive);
  body << "</div>";

  body << "<h2>" << html_escape(tr("web.settings_policy")) << "</h2><div class=\"grid\">";
  const std::vector<std::string> levels{"error", "warn", "ignore"};
  body << select_field("web.settings_metadata", "metadata", view.cfg.policy.metadata, levels);
  body << select_field("web.settings_metadata_fields", "metadata_fields",
                       view.cfg.policy.metadata_fields, levels);
  body << select_field("web.settings_signature", "signature", view.cfg.policy.signature,
                       levels);
  body << select_field("web.settings_unsigned_apk", "unsigned_apk",
                       view.cfg.policy.unsigned_apk, {"error", "warn", "ignore", "sign"});
  body << select_field("web.settings_signer_mismatch", "signer_mismatch",
                       view.cfg.policy.signer_mismatch, levels);
  body << select_field("web.settings_downgrade", "downgrade", view.cfg.policy.downgrade, levels);
  body << select_field("web.settings_duplicate", "duplicate", view.cfg.policy.duplicate, levels);
  body << select_field("web.settings_debuggable", "debuggable", view.cfg.policy.debuggable,
                       levels);
  body << select_field("web.settings_file_name", "file_name", view.cfg.policy.file_name, levels);
  body << select_field("web.settings_target_sdk", "target_sdk", view.cfg.policy.target_sdk,
                       levels);
  body << select_field("web.settings_metadata_build", "metadata_build",
                       view.cfg.policy.metadata_build, levels);
  body << checked_box("web.settings_allow_replace", "allow_replace",
                      view.cfg.policy.allow_replace);
  body << checked_box("web.settings_create_metadata", "create_metadata",
                      view.cfg.policy.create_metadata);
  body << checked_box("web.settings_auto_icon", "auto_icon", view.cfg.policy.auto_icon);
  body << checked_box("web.settings_refresh_icon", "refresh_icon",
                      view.cfg.policy.refresh_icon);
  body << "</div>";

  body << "<h2>" << html_escape(tr("web.settings_update")) << "</h2><div class=\"grid\">";
  body << checked_box("web.settings_rename_apks", "rename_apks", view.cfg.update.rename_apks);
  body << checked_box("web.settings_use_date_from_apk", "use_date_from_apk",
                      view.cfg.update.use_date_from_apk);
  body << checked_box("web.settings_pretty", "pretty", view.cfg.update.pretty);
  body << checked_box("web.settings_clean", "clean", view.cfg.update.clean);
  body << checked_box("web.settings_resize_icons", "resize_icons",
                      view.cfg.update.resize_icons);
  body << checked_box("web.settings_allow_disabled_algorithms", "allow_disabled_algorithms",
                      view.cfg.update.allow_disabled_algorithms);
  body << checked_box("web.settings_delete_unknown", "delete_unknown",
                      view.cfg.update.delete_unknown);
  body << "</div>";

  body << "<h2>" << html_escape(tr("web.settings_ui")) << "</h2><div class=\"grid\">";
  body << select_field("web.settings_detail", "detail", view.cfg.ui.detail,
                       {"summary", "normal", "full"});
  body << text_field("web.settings_unchanged_fold", "unchanged_fold",
                     std::to_string(view.cfg.ui.unchanged_fold));
  body << select_field("web.settings_language", "language", view.cfg.ui.language,
                       supported_languages());
  body << checked_box("web.settings_show_unchanged", "show_unchanged",
                      view.cfg.ui.show_unchanged);
  body << "</div>";

  body << "<h2>" << html_escape(tr("web.settings_web")) << "</h2><div class=\"grid\">";
  body << text_field("web.settings_listen", "web_listen", view.cfg.web.listen);
  body << text_field("web.settings_max_upload_mb", "max_upload_mb",
                     std::to_string(view.cfg.web.max_upload_mb));
  body << text_field("web.settings_max_upload_files", "max_upload_files",
                     std::to_string(view.cfg.web.max_upload_files));
  body << "</div>";
  body << "<div class=\"actions\"><button type=\"submit\">" << html_escape(tr("web.save"))
       << "</button></div>";
  body << "</form>";

  body << "<h2>" << html_escape(tr("web.settings_repo_section")) << "</h2>";
  body << "<div class=\"card\"><dl class=\"kv\">";
  body << "<dt>" << html_escape(tr("web.settings_repo_exists")) << "</dt><dd>"
       << (view.repo_exists ? html_escape(tr("common.yes")) : html_escape(tr("common.no")))
       << "</dd>";
  body << "<dt>config.yml</dt><dd class=\"mono\">" << html_escape(view.repo_config) << " — "
       << (view.conf_ok ? html_escape(tr("common.ok"))
                        : html_escape(tr("web.settings_conf_error") + ": " + view.conf_error))
       << "</dd>";
  if (view.conf_ok) {
    body << "<dt>repo_url</dt><dd class=\"mono\">" << html_escape(view.repo_url) << "</dd>";
    body << "<dt>repo_keyalias</dt><dd class=\"mono\">" << html_escape(view.keyalias)
         << "</dd>";
    body << "<dt>keystore</dt><dd class=\"mono\">" << html_escape(view.keystore);
    if (!view.keystore.empty()) {
      body << " — "
           << (view.keystore_exists
                   ? (view.keystore_readable ? html_escape(tr("web.settings_key_ok"))
                                             : html_escape(tr("web.settings_key_unreadable")))
                   : html_escape(tr("web.settings_key_missing")));
      if (!view.keystore_mode.empty()) body << " (" << html_escape(view.keystore_mode) << ")";
      if (view.keystore_perm_loose) {
        body << " <span class=\"badge warn\">" << html_escape(tr("web.settings_key_perm"))
             << "</span>";
      }
    }
    body << "</dd>";
  }
  body << "</dl>";
  body << "<form method=\"post\" action=\"/settings/init-repo\" class=\"inline-form\">"
       << "<button type=\"submit\" class=\"secondary\">"
       << html_escape(tr("web.settings_init_repo")) << "</button></form>";
  if (view.can_create_key) {
    body << " <form method=\"post\" action=\"/settings/create-key\" class=\"inline-form\">"
         << "<label class=\"check\"><input type=\"checkbox\" name=\"confirm\" value=\"1\">"
         << html_escape(tr("web.settings_create_key_confirm")) << "</label>"
         << "<button type=\"submit\">" << html_escape(tr("web.settings_create_key"))
         << "</button></form>";
  }
  body << "</div>";
  return shell(tr("web.settings_title"), body.str());
}

string page_message(const string& title, const string& body_text) {
  std::ostringstream body;
  body << "<h1>" << html_escape(title) << "</h1><p>" << html_escape(body_text)
       << "</p><p><a href=\"/\">" << html_escape(tr("web.nav_home")) << "</a></p>";
  return shell(title, body.str());
}

}  // namespace frt::web
