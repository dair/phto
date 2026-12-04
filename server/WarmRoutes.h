#pragma once

#include <crow.h>

#include "AuthMiddleware.h"

namespace server {

class WarmUp;

/// Registers POST/GET/DELETE /derivatives/warm (admin only; plan 0023 §16.4). `warm` must outlive the app.
void registerWarmRoutes(crow::App<AuthMiddleware>& app, WarmUp& warm);

} // namespace server
