#pragma once

#include <crow.h>

#include <cstdint>

#include "AuthMiddleware.h"
#include "MediaUrl.h"
#include "RenditionContext.h"

namespace imager {

class Imager;

} // namespace imager

namespace server {

/// Registers PUT /items, GET/DELETE /items/{id}, GET /items/{id}/content. All require a Bearer token (the content route
/// also accepts a signed media URL). Upload size limits are enforced while the request is read (server/Upload:
/// installRequestPolicy). `rc` wires renditions (negotiation, derivative serving, purge on delete, eager thumbnails);
/// `media` mints the `contentUrl`s of `mediaUrls=true` (signed media URLs are only ever accepted on the content route,
/// by the middleware).
void registerItemRoutes(
  crow::App<AuthMiddleware>& app, imager::Imager& imager, const RenditionContext& rc, const MediaUrlContext& media
);

} // namespace server
