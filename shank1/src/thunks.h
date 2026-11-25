#pragma once

namespace shank1 {

class CpuRuntime;

void RegisterLibcThunks(CpuRuntime& rt);
void RegisterLibStdCxxThunks(CpuRuntime& rt);
void RegisterMacOSThunks(CpuRuntime& rt);
void RegisterFmodThunks(CpuRuntime& rt);
void RegisterSteamThunks(CpuRuntime& rt);
void RegisterSdlAndMetalThunks(CpuRuntime& rt);

} // namespace shank1
