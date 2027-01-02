#pragma once
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "BleRecovery.h"
#include "MeshDiagnostics.h"
#include "MercuryCommands.h"

// R09.2: service CAPS providers for WP-08 / R09.2 modules, plus the single
// registration hook into the WP-01 CommandRegistry.
//
// Unified CAPS stays owned by the one dispatcher: CAPS prints one NAME=STATE
// line per provider registered with CommandRegistry::addCapsProvider(). This
// file adds providers for MERCURY, NH_MESH and BLE_RECOVERY and registers the
// MSG and MESH commands. It does not add a CAPS command of its own.
//
// States: AVAILABLE / UNCONFIGURED / UNREACHABLE / AUTH_REQUIRED / NOT_IMPLEMENTED.
//   MERCURY       from MercuryClient::state(): AVAILABLE only after a fresh
//                 successful gateway exchange.
//   NH_MESH       NOT_IMPLEMENTED while no NH-MESH/Reticulum port is linked.
//   BLE_RECOVERY  DISABLED/unconfigured -> UNCONFIGURED; UP -> AVAILABLE;
//                 retrying, idle-before-start or FALLBACK -> UNREACHABLE.
//
// Integration (WP-01 Commands.h declares a weak hook):
//   __attribute__((weak)) void registerExternalCommands(CommandRegistry&) {}
// The strong definition lives in MercuryModule.cpp and calls
// wp08_register(registry). Until WP-01 is merged, MercuryModule.cpp compiles
// to nothing.

namespace nh {

enum class ServiceCap : uint8_t { Available, Unconfigured, Unreachable, AuthRequired, NotImplemented };

inline const char* serviceCapName(ServiceCap s) {
  switch (s) {
    case ServiceCap::Available: return "AVAILABLE";
    case ServiceCap::Unconfigured: return "UNCONFIGURED";
    case ServiceCap::Unreachable: return "UNREACHABLE";
    case ServiceCap::AuthRequired: return "AUTH_REQUIRED";
    case ServiceCap::NotImplemented: return "NOT_IMPLEMENTED";
  }
  return "NOT_IMPLEMENTED";
}

inline ServiceCap mercuryServiceCap(mercury::GwState s) {
  switch (s) {
    case mercury::GwState::AVAILABLE: return ServiceCap::Available;
    case mercury::GwState::UNCONFIGURED: return ServiceCap::Unconfigured;
    case mercury::GwState::AUTH_REQUIRED: return ServiceCap::AuthRequired;
    case mercury::GwState::NOT_IMPLEMENTED: return ServiceCap::NotImplemented;
    case mercury::GwState::UNREACHABLE: return ServiceCap::Unreachable;
  }
  return ServiceCap::Unreachable;
}

inline ServiceCap meshServiceCap(mesh::MeshState s) {
  switch (s) {
    case mesh::MeshState::Available: return ServiceCap::Available;
    case mesh::MeshState::Unconfigured: return ServiceCap::Unconfigured;
    case mesh::MeshState::Unreachable: return ServiceCap::Unreachable;
    case mesh::MeshState::Unsupported: return ServiceCap::NotImplemented;
  }
  return ServiceCap::NotImplemented;
}

template <typename Driver>
inline ServiceCap bleRecoveryCap(const BleRecovery<Driver>& r) {
  switch (r.state()) {
    case BleRecState::Disabled: return ServiceCap::Unconfigured;
    case BleRecState::UP: return r.up() ? ServiceCap::Available : ServiceCap::Unreachable;
    default: return ServiceCap::Unreachable;
  }
}

}  // namespace nh

#if defined(NH_MERCURY_HAVE_REGISTRY)
namespace nh {

struct Wp08Services {
  mercury::MercuryService* mercury = nullptr;
  mesh::MeshDiagnostics* mesh = nullptr;
  ServiceCap (*bleRecovery)() = nullptr;  // optional; nullptr -> not registered
  mercury::ClockFn clock = nullptr;
};

inline Wp08Services& wp08() { static Wp08Services s; return s; }

inline CapState toCap(ServiceCap s) {
  switch (s) {
    case ServiceCap::Available: return CapState::Available;
    case ServiceCap::Unconfigured: return CapState::Unconfigured;
    case ServiceCap::Unreachable: return CapState::Unreachable;
    case ServiceCap::AuthRequired: return CapState::AuthRequired;
    case ServiceCap::NotImplemented: return CapState::NotImplemented;
  }
  return CapState::NotImplemented;
}

inline CapState capMercury() {
  if (!wp08().mercury) return CapState::NotImplemented;
  uint32_t now = wp08().clock ? wp08().clock() : 0;
  return toCap(mercuryServiceCap(wp08().mercury->client().state(now)));
}
inline CapState capMesh() {
  if (!wp08().mesh) return CapState::NotImplemented;
  return toCap(meshServiceCap(wp08().mesh->backend().state()));
}
inline CapState capBleRecovery() { return wp08().bleRecovery ? toCap(wp08().bleRecovery()) : CapState::NotImplemented; }

class ReplyMeshOut : public mesh::MeshOut {
 public:
  explicit ReplyMeshOut(Reply& r) : r_(r) {}
  void line(const char* s) override { r_.line(s); }
 private:
  Reply& r_;
};

inline void meshHandler(CmdContext& ctx) {
  if (!wp08().mesh) { ctx.out.line("MESH=NOT_IMPLEMENTED"); return; }
  ReplyMeshOut out(ctx.out);
  char cmd[LINE_CAP + 1];
  snprintf(cmd, sizeof cmd, "%s", ctx.command);
  wp08().mesh->command(cmd, out);
}

// Registers MSG and MESH commands and the MERCURY / NH_MESH (/ BLE_RECOVERY)
// CAPS providers with the single authoritative registry.
inline bool wp08_register(CommandRegistry& reg, const Wp08Services& svc) {
  wp08() = svc;
  bool ok = true;
  if (svc.mercury) ok = mercury::mercury_register_commands(reg, *svc.mercury, svc.clock) && ok;
  ok = reg.add({"MESH RNS CAPS", "nh-mesh", "MESH RNS CAPS", meshHandler, CMD_NONE, 0, 0}) && ok;
  ok = reg.add({"MESH RNS STATUS", "nh-mesh", "MESH RNS STATUS", meshHandler, CMD_NONE, 0, 0}) && ok;
  ok = reg.add({"MESH RNS INTERFACES", "nh-mesh", "MESH RNS INTERFACES", meshHandler, CMD_NONE, 0, 0}) && ok;
  ok = reg.add({"MESH RNS ANNOUNCES", "nh-mesh", "MESH RNS ANNOUNCES", meshHandler, CMD_NONE, 0, 0}) && ok;
  ok = reg.add({"MESH RNS PATHS", "nh-mesh", "MESH RNS PATHS", meshHandler, CMD_NONE, 0, 0}) && ok;
  ok = reg.addCapsProvider("MERCURY", capMercury) && ok;
  ok = reg.addCapsProvider("NH_MESH", capMesh) && ok;
  if (svc.bleRecovery) ok = reg.addCapsProvider("BLE_RECOVERY", capBleRecovery) && ok;
  return ok;
}

}  // namespace nh
#endif
