#pragma once
// OverlayRows.h: 11-Domain Studio Row Builder, Preset Switcher, and Live Creation Engine C-ABI Client.
// Original work, MIT.

#include "../ui/RawStudioUi.h"
#include "../engine_rt/rt_gui_bridge.h"

#include <string>
#include <vector>

namespace SB::Proxy {

struct StudioUiState {
    int   hwTier         = 3;
    int   presetSlot     = 1;
    int   liveShaderPass = 0;
    bool  liveShaderGlsl = false;
    float menuSnow       = -1.0f;
    float menuRain       = -1.0f;
    bool  syncedInitial  = false;
};

struct StudioRowCallbacks {
    void (*saveCurrent)();
    void (*loadSlot)(int slot);
    void (*forceReload)();
    bool (*compileClipboard)();
};

raw::rt::RawGuiEngineVars OverlayQueryEngineVars();
void OverlayPushEngineVar(raw::rt::GuiEngineVar id, float val);
void OverlaySyncInitialTier(StudioUiState& st);
void OverlayApplyTierPreset(int tier, StudioUiState& st, std::string& outStatus);
void OverlaySaveEngineIniIfLoaded();

std::vector<raw::ui::StudioRow> OverlayBuildRows(int tab, const StudioUiState& st, int* outNavCells = nullptr, int* outAiActors = nullptr);

void OverlayApplyRowEdit(int tab, int row, int dir, bool hasDirectNorm, float directNorm, float fineMult,
                         StudioUiState& st, const StudioRowCallbacks& cb, std::string& ioStatus, uint32_t& ioSavedFrames);

}  // namespace SB::Proxy

