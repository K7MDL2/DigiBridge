#include "hamlib/rig.h"

extern struct rig_caps netrigctl_caps;

struct rig_caps *rig_get_caps(rig_model_t model)
{
    if (model == RIG_MODEL_NETRIGCTL)
    {
        return &netrigctl_caps;
    }
    rig_debug(RIG_DEBUG_ERR, "Isolated streaming client: unsupported model %lu\n",
              model);
    return NULL;
}

int rig_check_backend(rig_model_t model)
{
    return rig_get_caps(model) ? RIG_OK : -RIG_ENAVAIL;
}

int rig_probe_first(hamlib_port_t *port)
{
    (void)port;
    rig_debug(RIG_DEBUG_ERR, "Physical probing is unavailable in the NET-only client\n");
    return RIG_MODEL_NONE;
}

int rig_probe_all_backends(hamlib_port_t *port, rig_probe_func_t callback,
                           rig_ptr_t data)
{
    (void)port;
    (void)callback;
    (void)data;
    rig_debug(RIG_DEBUG_ERR, "Physical probing is unavailable in the NET-only client\n");
    return -RIG_ENAVAIL;
}

int read_icom_frame(hamlib_port_t *port, const unsigned char buffer[], size_t length)
{
    (void)port;
    (void)buffer;
    (void)length;
    rig_debug(RIG_DEBUG_ERR, "Physical CI-V framing is unavailable in the NET-only client\n");
    return -RIG_ENAVAIL;
}
