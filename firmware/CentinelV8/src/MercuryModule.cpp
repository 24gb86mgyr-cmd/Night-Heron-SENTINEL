// R09 WP-08 / R09.2 module entry: strong definition of the WP-01 extension
// hook registerExternalCommands(). Compiled into the sketch automatically
// from src/. When WP-01 CommandRegistry.h is not present this file is empty.
#include "ServiceCaps.h"

#if defined(NH_MERCURY_HAVE_REGISTRY)
#include <Arduino.h>

namespace nh {
namespace mercury {

static NullTransport transport;  // no gateway link in this build -> NOT_IMPLEMENTED
static void nonce(char out[NONCE_LEN + 1]) {
  uint8_t b[16];
  for (int i = 0; i < 16; ++i) b[i] = uint8_t(esp_random() >> (8 * (i & 3)));
  b[6] = uint8_t((b[6] & 0x0F) | 0x40);  // UUID v4
  b[8] = uint8_t((b[8] & 0x3F) | 0x80);
  snprintf(out, NONCE_LEN + 1, "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
           b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7], b[8], b[9], b[10], b[11], b[12], b[13], b[14], b[15]);
}
static uint32_t clockMs() { return millis(); }

}  // namespace mercury

static mesh::NullMeshBackend nullMesh;

void registerExternalCommands(CommandRegistry& reg) {
  static mercury::GatewayConfig cfg = mercury::loadGatewayConfig();
  static mercury::Client client(mercury::transport, cfg, mercury::nonce);
  static mercury::MercuryService service(client);
  static mesh::MeshDiagnostics meshDiag(nullMesh);
  Wp08Services s;
  s.mercury = &service;
  s.mesh = &meshDiag;
  s.clock = mercury::clockMs;
  wp08_register(reg, s);
}

}  // namespace nh
#endif
