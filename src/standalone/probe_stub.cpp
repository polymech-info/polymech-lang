#include "media/probe.hpp"

namespace media::probe {

// Standalone pm-client has no libmagic. The host image provides probe_file.
ProbeResult probe_file(const std::filesystem::path&, const ProbeOptions&)
{
    ProbeResult result;
    result.ok = false;
    result.error = "probe not installed";
    return result;
}

} // namespace media::probe
