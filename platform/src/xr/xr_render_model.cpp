#include "xr_render_model.h"

#include "port/port.h"

#include <string.h>

namespace xrmodel {
namespace {

PFN_xrEnumerateRenderModelPathsFB sEnumerate = nullptr;
PFN_xrGetRenderModelPropertiesFB sProperties = nullptr;
PFN_xrLoadRenderModelFB sLoad = nullptr;

}  // namespace

void init(XrInstance instance) {
    xrGetInstanceProcAddr(instance, "xrEnumerateRenderModelPathsFB", (PFN_xrVoidFunction*)&sEnumerate);
    xrGetInstanceProcAddr(instance, "xrGetRenderModelPropertiesFB", (PFN_xrVoidFunction*)&sProperties);
    xrGetInstanceProcAddr(instance, "xrLoadRenderModelFB", (PFN_xrVoidFunction*)&sLoad);
}

bool available() { return sEnumerate && sProperties && sLoad; }

bool loadAll(XrInstance instance, XrSession session, std::vector<Model>* out) {
    out->clear();
    if (!available()) {
        return true;
    }
    uint32_t count = 0;
    if (XR_FAILED(sEnumerate(session, 0, &count, nullptr))) {
        port_log("XR render models: no paths");
        return true;
    }
    std::vector<XrRenderModelPathInfoFB> paths(count, {XR_TYPE_RENDER_MODEL_PATH_INFO_FB});
    if (count == 0 || XR_FAILED(sEnumerate(session, count, &count, paths.data()))) {
        return true;
    }
    bool complete = true;
    for (const XrRenderModelPathInfoFB& info : paths) {
        char pathName[XR_MAX_PATH_LENGTH] = {};
        uint32_t n = 0;
        xrPathToString(instance, info.path, sizeof(pathName), &n, pathName);
        // Only the controllers (the runtime also lists keyboards, which stay
        // unavailable without one paired).
        if (strncmp(pathName, "/model_fb/controller/", 21) != 0) {
            continue;
        }
        // Ask for the richer glTF subset (it may carry the textures the
        // first one leaves out).
        XrRenderModelCapabilitiesRequestFB caps{XR_TYPE_RENDER_MODEL_CAPABILITIES_REQUEST_FB};
        caps.flags = XR_RENDER_MODEL_SUPPORTS_GLTF_2_0_SUBSET_2_BIT_FB;
        XrRenderModelPropertiesFB props{XR_TYPE_RENDER_MODEL_PROPERTIES_FB};
        props.next = &caps;
        XrResult res = sProperties(session, info.path, &props);
        if (res == XR_RENDER_MODEL_UNAVAILABLE_FB || props.modelKey == XR_NULL_RENDER_MODEL_KEY_FB) {
            port_log("XR render models: %s not ready (%d)", pathName, (int)res);
            complete = false;
            continue;
        }
        if (XR_FAILED(res)) {
            port_log("XR render models: %s properties failed (%d)", pathName, (int)res);
            continue;
        }
        XrRenderModelLoadInfoFB load{XR_TYPE_RENDER_MODEL_LOAD_INFO_FB};
        load.modelKey = props.modelKey;
        XrRenderModelBufferFB buf{XR_TYPE_RENDER_MODEL_BUFFER_FB};
        if (XR_FAILED(sLoad(session, &load, &buf)) || buf.bufferCountOutput == 0) {
            port_log("XR render models: %s size query failed", pathName);
            complete = false;
            continue;
        }
        Model m;
        m.glb.resize(buf.bufferCountOutput);
        buf.bufferCapacityInput = buf.bufferCountOutput;
        buf.buffer = m.glb.data();
        if (XR_FAILED(sLoad(session, &load, &buf))) {
            port_log("XR render models: %s load failed", pathName);
            complete = false;
            continue;
        }
        m.path = pathName;
        m.name = props.modelName;
        m.vendorId = props.vendorId;
        m.modelVersion = props.modelVersion;
        m.flags = props.flags;
        port_log("XR render models: %s is \"%s\" (vendor %u, version %llu, flags %llx), %zu bytes", pathName, props.modelName,
                 props.vendorId, (unsigned long long)props.modelVersion, (unsigned long long)props.flags, m.glb.size());
        out->push_back(std::move(m));
    }
    return complete;
}

}  // namespace xrmodel
