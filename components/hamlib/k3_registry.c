#include "hamlib/rig.h"

extern struct rig_caps k3_caps;

struct rig_caps *rig_get_caps(rig_model_t model)
{
    if (model == RIG_MODEL_K3) {
        return &k3_caps;
    }
    rig_debug(RIG_DEBUG_ERR, "DigiBridge Hamlib spike: model %lu is not compiled\n", model);
    return NULL;
}

int rig_check_backend(rig_model_t model)
{
    if (model == RIG_MODEL_K3) {
        return RIG_OK;
    }
    rig_debug(RIG_DEBUG_ERR, "DigiBridge Hamlib spike: unsupported backend %lu\n", model);
    return -RIG_ENAVAIL;
}
