#include "checks.hpp"

#include <algorithm>
#include <cctype>
#include <map>
#include <set>

#include "apk.hpp"
#include "i18n.hpp"
#include "scan.hpp"

namespace frt {
namespace {

std::string lower_hex(const std::string& s) {
  std::string out;
  for (char c : s) {
    if (std::isxdigit(static_cast<unsigned char>(c))) out.push_back(static_cast<char>(std::tolower(c)));
  }
  return out;
}

bool allowed_key(const MetadataInfo& m, const std::string& signer) {
  std::string want = lower_hex(signer);
  for (const auto& k : m.allowed_keys) {
    if (lower_hex(k) == want) return true;
  }
  return false;
}

bool has_build(const MetadataInfo& m, long long version_code, bool* disabled) {
  for (const auto& b : m.builds) {
    if (b.version_code == version_code) {
      if (disabled) *disabled = b.disable;
      return true;
    }
  }
  return false;
}

std::string join_versions(const std::vector<long long>& v) {
  std::string out;
  for (long long x : v) {
    if (!out.empty()) out += ", ";
    out += std::to_string(x);
  }
  return out;
}

std::string list_missing(const MetadataInfo& m) {
  std::string out;
  auto add = [&](const std::string& s) {
    if (!out.empty()) out += ", ";
    out += s;
  };
  if (m.display_name().empty()) add("Name/AutoName");
  if (m.get("Summary").empty()) add("Summary");
  if (m.get("Description").empty()) add("Description");
  if (m.get("License").empty()) add("License");
  auto it = m.lists.find("Categories");
  if (it == m.lists.end() || it->second.empty()) add("Categories");
  return out;
}

}  // namespace

bool is_valid_appid(const std::string& id) {
  if (id.empty()) return false;
  bool dot = false;
  std::size_t start = 0;
  while (start <= id.size()) {
    auto end = id.find('.', start);
    std::string part = id.substr(start, end == std::string::npos ? std::string::npos : end - start);
    if (part.empty()) return false;
    if (!std::isalpha(static_cast<unsigned char>(part.front())) && part.front() != '_') return false;
    for (char c : part) {
      if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '_')) return false;
    }
    if (end == std::string::npos) break;
    dot = true;
    start = end + 1;
  }
  return dot;
}

std::string canonical_fingerprint(const std::string& s) { return lower_hex(s); }

int count_issues(const std::vector<Issue>& issues, Severity sev) {
  return static_cast<int>(std::count_if(issues.begin(), issues.end(),
                                        [&](const Issue& i) { return i.sev == sev; }));
}

bool has_blocking(const std::vector<Issue>& issues) {
  return count_issues(issues, Severity::Block) > 0;
}

bool needs_acknowledgement(const std::vector<Issue>& issues) {
  static const std::set<std::string> codes = {
      "apk.signature", "apk.unsigned", "apk.signer_mismatch", "apk.downgrade",
      "apk.duplicate", "apk.debuggable", "meta.missing", "meta.invalid",
  };
  for (const auto& i : issues) {
    if (i.sev == Severity::Block) continue;
    if (i.sev == Severity::Warn && codes.count(i.code)) return true;
  }
  return false;
}

std::vector<Issue> run_checks(const CheckInput& in) {
  std::vector<Issue> r;
  if (in.apks == nullptr || in.policy == nullptr) return r;
  const Policy& pol = *in.policy;
  const RepoState* st = in.state;
  const std::vector<ApkInfo>& apks = *in.apks;

  // Incoming duplicates: one versionCode may only have one content hash.
  std::map<std::pair<std::string, long long>, const ApkInfo*> by_version;
  std::map<std::string, std::set<long long>> app_versions;

  for (const auto& a : apks) {
    const std::string id = a.package;
    if (!a.error.empty()) {
      r.push_back({Severity::Block, "apk.unreadable",
                   trf("check.apk.unreadable", a.path.filename().string(), a.error), a.error, a.path});
      continue;
    }
    if (a.package.empty() || a.version_code <= 0) {
      r.push_back({Severity::Block, "apk.id",
                   trf("check.apk.id", a.path.filename().string()), {}, a.path});
      continue;
    }
    if (!is_valid_appid(id)) {
      r.push_back({Severity::Block, "apk.appid",
                   trf("check.apk.appid", id, a.path.filename().string()), {}, a.path});
    } else {
      r.push_back({Severity::Ok, "apk.id.ok",
                   trf("check.apk.id_ok", id, a.version_code), {}, a.path});
    }

    app_versions[id].insert(a.version_code);

    const std::string want_name = apk_canonical_name(id, a.version_code);
    if (a.path.filename().string() != want_name) {
      auto sev = policy_severity(pol.file_name, Severity::Warn);
      if (sev != Severity::Ok) {
        r.push_back({sev, "apk.file_name",
                     trf("check.apk.file_name", a.path.filename().string(), want_name), {}, a.path});
      }
    }

    auto [it, inserted] = by_version.emplace(std::make_pair(id, a.version_code), &a);
    if (!inserted) {
      if (!it->second->sha256.empty() && !a.sha256.empty() &&
          it->second->sha256 != a.sha256) {
        auto sev = policy_severity(pol.duplicate, Severity::Block);
        if (sev != Severity::Ok) {
          r.push_back({sev, "apk.duplicate",
                       trf("check.apk.incoming_duplicate", id, a.version_code,
                           it->second->path.filename().string(), a.path.filename().string()),
                       {}, a.path});
        }
      } else {
        r.push_back({Severity::Warn, "apk.incoming_same",
                     trf("check.apk.incoming_same", id, a.version_code), {}, a.path});
      }
    }

    // ---- signature -------------------------------------------------------
    if (a.unsigned_apk()) {
      if (pol.unsigned_apk == "sign") {
        r.push_back({Severity::Warn, "apk.unsigned",
                     trf("check.apk.will_sign", a.path.filename().string()), {}, a.path});
      } else {
        auto sev = policy_severity(pol.unsigned_apk, Severity::Block);
        if (sev != Severity::Ok) {
          r.push_back({sev, "apk.unsigned",
                       trf("check.apk.unsigned", a.path.filename().string()), {}, a.path});
        }
      }
    } else if (!a.signature_ok) {
      auto sev = policy_severity(pol.signature, Severity::Block);
      if (sev != Severity::Ok) {
        r.push_back({sev, "apk.signature",
                     trf("check.apk.signature", a.path.filename().string()), {}, a.path});
      }
    } else {
      r.push_back({Severity::Ok, "apk.signature.ok",
                   trf("check.apk.signature_ok", a.path.filename().string(),
                       short_fingerprint(a.signer)),
                   {}, a.path});
    }
    if (a.signers.size() > 1) {
      r.push_back({Severity::Warn, "apk.multi_signers",
                   trf("check.apk.multi_signers", a.path.filename().string(), a.signers.size()), {}, a.path});
    }
    if (a.target_sdk >= 30 && !a.v2_signed) {
      r.push_back({Severity::Warn, "apk.v2_missing",
                   trf("check.apk.v2_missing", a.path.filename().string(), a.target_sdk), {}, a.path});
    }
    if (a.debuggable || a.test_only) {
      auto sev = policy_severity(pol.debuggable, Severity::Block);
      if (sev != Severity::Ok) {
        r.push_back({sev, "apk.debuggable",
                     trf("check.apk.debuggable", a.path.filename().string(),
                         a.debuggable ? "debuggable" : "testOnly"),
                     {}, a.path});
      }
    }
    if (a.version_name.empty()) {
      r.push_back({Severity::Warn, "apk.version_name",
                   trf("check.apk.version_name", a.path.filename().string()), {}, a.path});
    }
    if (a.target_sdk > 0 && a.target_sdk < 23) {
      auto sev = policy_severity(pol.target_sdk, Severity::Warn);
      if (sev != Severity::Ok) {
        r.push_back({sev, "apk.target_sdk",
                     trf("check.apk.target_sdk", a.path.filename().string(), a.target_sdk), {}, a.path});
      }
    }
    if (a.target_sdk == 0) {
      r.push_back({Severity::Warn, "apk.no_target_sdk",
                   trf("check.apk.no_target_sdk", a.path.filename().string()), {}, a.path});
    }
    if (a.min_sdk > 0 && a.target_sdk > 0 && a.min_sdk > a.target_sdk) {
      r.push_back({Severity::Warn, "apk.sdk_order",
                   trf("check.apk.sdk_order", a.path.filename().string(), a.min_sdk, a.target_sdk), {}, a.path});
    }

    // ---- metadata --------------------------------------------------------
    const MetadataInfo* m = nullptr;
    if (in.metadata != nullptr) {
      auto mit = in.metadata->find(id);
      if (mit != in.metadata->end()) m = &mit->second;
    }
    if (m == nullptr || !m->exists) {
      if (pol.create_metadata) {
        r.push_back({Severity::Warn, "meta.create",
                     trf("check.meta.create", id), {}, a.path});
      } else {
        auto sev = policy_severity(pol.metadata, Severity::Block);
        if (sev != Severity::Ok) {
          r.push_back({sev, "meta.missing", trf("check.meta.missing", id), {}, a.path});
        }
      }
    } else if (!m->ok) {
      r.push_back({Severity::Block, "meta.invalid",
                   trf("check.meta.invalid", id, m->error), m->error, m->path});
    } else {
      std::string missing = list_missing(*m);
      if (!missing.empty()) {
        auto sev = policy_severity(pol.metadata_fields, Severity::Warn);
        if (sev != Severity::Ok) {
          r.push_back({sev, "meta.fields",
                       trf("check.meta.fields", id, missing), {}, m->path});
        }
      } else {
        r.push_back({Severity::Ok, "meta.fields.ok", trf("check.meta.fields_ok", id), {}, m->path});
      }

      bool disabled = false;
      bool has = has_build(*m, a.version_code, &disabled);
      if (has && disabled) {
        r.push_back({Severity::Block, "meta.build_disabled",
                     trf("check.meta.build_disabled", id, a.version_code), {}, m->path});
      }
      if (!has) {
        if (a.unsigned_apk() && pol.unsigned_apk == "sign") {
          r.push_back({Severity::Block, "meta.build_missing_sign",
                       trf("check.meta.build_missing_sign", id, a.version_code), {}, m->path});
        } else {
          auto sev = policy_severity(pol.metadata_build, Severity::Warn);
          if (sev != Severity::Ok) {
            r.push_back({sev, "meta.build_missing",
                         trf("check.meta.build_missing", id, a.version_code), {}, m->path});
          }
        }
      } else {
        for (const auto& b : m->builds) {
          if (b.version_code == a.version_code && !b.version_name.empty() &&
              !a.version_name.empty() && b.version_name != a.version_name) {
            r.push_back({Severity::Warn, "meta.build_version_name",
                         trf("check.meta.build_version_name", id, a.version_code,
                             b.version_name, a.version_name),
                         {}, m->path});
          }
        }
      }
    }

    // ---- relation to the published repository ----------------------------
    if (st == nullptr || !st->ok) continue;
    auto app_it = st->apps.find(id);
    if (app_it == st->apps.end() || app_it->second.versions.empty()) {
      r.push_back({Severity::Ok, "repo.new", trf("check.repo.new", id, a.version_code), {}, a.path});
      continue;
    }
    const PublishedApp& app = app_it->second;
    long long latest = 0;
    for (const auto& [vc, v] : app.versions) {
      (void)v;
      if (vc > latest) latest = vc;
    }
    if (a.version_code < latest) {
      auto sev = policy_severity(pol.downgrade, Severity::Block);
      if (sev != Severity::Ok) {
        r.push_back({sev, "apk.downgrade",
                     trf("check.apk.downgrade", id, a.version_code, latest), {}, a.path});
      }
    } else if (a.version_code == latest) {
      auto v = app.versions.find(a.version_code);
      if (v != app.versions.end() && !v->second.sha256.empty() && !a.sha256.empty() &&
          v->second.sha256 == a.sha256) {
        r.push_back({Severity::Ok, "repo.same", trf("check.repo.same", id, a.version_code), {}, a.path});
      } else if (v != app.versions.end()) {
        auto sev = policy_severity(pol.duplicate, Severity::Block);
        if (pol.allow_replace && sev == Severity::Block) sev = Severity::Warn;
        if (sev != Severity::Ok) {
          r.push_back({sev, "apk.duplicate",
                       trf("check.apk.duplicate", id, a.version_code,
                           short_fingerprint(v->second.sha256), short_fingerprint(a.sha256)),
                       {}, a.path});
        }
      }
    } else {
      r.push_back({Severity::Ok, "repo.newer",
                   trf("check.repo.newer", id, a.version_code, latest), {}, a.path});
    }

    // Signing key continuity.  Any published version's signer is authoritative
    // for the app; metadata may explicitly allow a new key.
    if (!a.signers.empty()) {
      std::string expected = app.preferred_signer;
      if (expected.empty()) {
        for (const auto& [vc, v] : app.versions) {
          (void)vc;
          if (!v.signer.empty()) {
            expected = v.signer;
            break;
          }
        }
      }
      if (!expected.empty() && lower_hex(expected) != lower_hex(a.signer)) {
        bool ok = m != nullptr && allowed_key(*m, a.signer);
        if (ok) {
          r.push_back({Severity::Ok, "apk.signer_allowed",
                       trf("check.apk.signer_allowed", id, short_fingerprint(a.signer)), {}, a.path});
        } else {
          auto sev = policy_severity(pol.signer_mismatch, Severity::Block);
          if (sev != Severity::Ok) {
            r.push_back({sev, "apk.signer_mismatch",
                         trf("check.apk.signer_mismatch", id,
                             short_fingerprint(a.signer), short_fingerprint(expected)),
                         {}, a.path});
          }
        }
      }
    }
  }

  // Summary per app when it ships more than one version at once.
  for (const auto& [id, versions] : app_versions) {
    if (versions.size() > 1) {
      std::vector<long long> v(versions.begin(), versions.end());
      r.push_back({Severity::Warn, "apk.multi_version",
                   trf("check.apk.multi_version", id, join_versions(v)), {}, {}});
    }
  }
  return r;
}

}  // namespace frt
