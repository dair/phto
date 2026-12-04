#include "WarmRoutes.h"

#include <transcode/Parse.h>

#include <exception>
#include <optional>
#include <string>
#include <string_view>

#include "AuthRoutes.h"
#include "Json.h"
#include "WarmUp.h"

namespace server {

namespace {

/// Parses ?size= (thumb|preview, default thumb). `full` is excluded on purpose: it is expensive and gains nothing.
std::optional<transcode::Preset> parseWarmSize(const crow::request& req) {
  // Crow decodes query values in place: an encoded NUL would silently truncate a value.
  if (const auto q = req.raw_url.find('?'); q != std::string::npos && req.raw_url.find("%00", q) != std::string::npos) {
    return std::nullopt;
  }
  const auto values = req.url_params.get_list("size", false);
  if (values.size() > 1) {
    return std::nullopt;
  }
  if (values.empty()) {
    return req.url_params.get("size") == nullptr ? std::optional{transcode::Preset::Thumb} : std::nullopt;
  }
  const auto p = transcode::parsePreset(values.front());
  return p && *p != transcode::Preset::Full ? p : std::nullopt;
}

crow::response postWarm(WarmUp& warm, const crow::request& req) {
  const auto size = parseWarmSize(req);
  if (!size) {
    return badRequest("size must be thumb or preview");
  }
  WarmUp::Status status;
  switch (warm.start(*size, status)) {
    case WarmUp::StartResult::Started:
      return jsonOk(202, warmJson(status));
    case WarmUp::StartResult::AlreadyRunning: {
      crow::json::wvalue body = warmJson(status); // the status body plus the usual error envelope
      body["error"]["code"] = "Conflict";
      body["error"]["message"] = "a warm-up is already running";
      return jsonOk(409, body);
    }
    case WarmUp::StartResult::Disabled:
      break;
  }
  return conflict("transcoding is disabled");
}

} // namespace

void registerWarmRoutes(crow::App<AuthMiddleware>& app, WarmUp& warm) {
  CROW_ROUTE(app, "/derivatives/warm").methods(crow::HTTPMethod::Post)([&app, &warm](const crow::request& req) {
    crow::response res;
    if (!requireAdmin(app, req, res)) {
      return res;
    }
    try {
      return postWarm(warm, req);
    } catch (const std::exception& e) {
      CROW_LOG_ERROR << "POST /derivatives/warm threw: " << e.what();
      return internalError();
    }
  });

  CROW_ROUTE(app, "/derivatives/warm").methods(crow::HTTPMethod::Get)([&app, &warm](const crow::request& req) {
    crow::response res;
    if (!requireAdmin(app, req, res)) {
      return res;
    }
    return jsonOk(200, warmJson(warm.status()));
  });

  CROW_ROUTE(app, "/derivatives/warm").methods(crow::HTTPMethod::Delete)([&app, &warm](const crow::request& req) {
    crow::response res;
    if (!requireAdmin(app, req, res)) {
      return res;
    }
    return jsonOk(200, warmJson(warm.cancel()));
  });
}

} // namespace server
