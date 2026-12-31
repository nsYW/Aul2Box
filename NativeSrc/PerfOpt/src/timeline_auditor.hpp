#pragma once

#include "common_opt.hpp"
#include "telemetry_hub.hpp"

namespace sopt {

AuditReport run_timeline_bottleneck_audit();
AuditReport run_timeline_bottleneck_audit_in_section(EDIT_SECTION* edit);

}
