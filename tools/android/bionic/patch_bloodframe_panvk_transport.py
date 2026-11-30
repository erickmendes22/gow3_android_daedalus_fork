#!/usr/bin/env python3
"""Use local compute images on the Mali/PanVK-only Bloodframe build.

The affected G720 reports direct-storage AHB sharing across two VkDevices.
Advertised per-usage features do not establish stable cross-device storage
and sampled image layout compatibility. Use the upstream transport-only
backend, but only if both directional transfer capabilities are present.
"""
from pathlib import Path
import sys
path = Path(sys.argv[1])
source = path.read_text()
marker = "GOW3_PANVK_TRANSFER_ONLY"
if marker not in source:
    old = """    this->diagnostics.ahbTransportMode = LSFG::selectAhbTransportMode(
        sampledInput, transferInput, storageOutput, transferOutput);"""
    new = old + """
    // GOW3_PANVK_TRANSFER_ONLY: imported AHBs are transport, never shader
    // storage. The local images remain optimal for sampling and compute.
    if (properties.vendorID == 0x13B5 &&
        this->diagnostics.driverId == VK_DRIVER_ID_MESA_PANVK) {
        this->diagnostics.ahbTransportMode =
            transferInput && transferOutput ? LSFG::AhbTransportMode::TransportOnly
                                             : LSFG::AhbTransportMode::Unsupported;
        std::cerr << "GOW3_PANVK_TRANSFER_ONLY supported="
                  << (transferInput && transferOutput) << '\\n';
    }"""
    if source.count(old) != 1:
        raise SystemExit("Pinned Bloodframe transport selector differs")
    path.write_text(source.replace(old, new, 1))
print("Verified Mali/PanVK local-image Bloodframe transport policy")
