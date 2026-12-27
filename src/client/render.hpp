#pragma once

#include <cstdint>
#include <ostream>
#include <string>

#include "json.hpp"

namespace frt::client {

std::string human_bytes(std::uint64_t bytes);
std::string status_label(const std::string& status);
std::string set_status_label(const std::string& status);
std::string job_state_label(const std::string& state);
std::string job_kind_label(const std::string& kind);

void print_info(const Json& info, std::ostream& out);
void print_repos(const Json& repos, std::ostream& out);
void print_apps(const Json& root, std::ostream& out);
void print_app(const Json& app, std::ostream& out);
void print_uploads(const Json& root, std::ostream& out);
void print_upload_detail(const Json& upload, std::ostream& out);
void print_preview(const Json& preview, bool show_unchanged, std::ostream& out);
void print_job(const Json& job, bool show_log, std::ostream& out);
void print_metadata(const Json& metadata, std::ostream& out);

}  // namespace frt::client
