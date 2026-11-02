// The controllers' own models from the runtime (XR_FB_render_model): a glTF
// binary (GLB) for each controller the headset has, placed at the grip pose.
#pragma once

#include <openxr/openxr.h>

#include <string>
#include <vector>

namespace xrmodel {

// After the instance exists, with the extension enabled.
void init(XrInstance instance);
bool available();

struct Model {
    std::string path;       // e.g. /model_fb/controller/right
    std::string name;       // the runtime's model name
    uint32_t vendorId = 0;
    uint64_t modelVersion = 0;
    uint64_t flags = 0;     // XR_RENDER_MODEL_SUPPORTS_GLTF_2_0_SUBSET_*
    std::vector<uint8_t> glb;
};

// Loads the controllers' models the runtime lists now (the session running).  Returns
// false while a model is not ready yet (try again later); `out` gets those
// that loaded.
bool loadAll(XrInstance instance, XrSession session, std::vector<Model>* out);

}  // namespace xrmodel
