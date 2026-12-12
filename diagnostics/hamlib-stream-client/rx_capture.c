#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "hamlib/rig.h"
#include "hamlib/port.h"
#include "rigstreamtest_util.h"

static int checked(int result, const char *operation)
{
    if (result != RIG_OK)
    {
        fprintf(stderr, "%s: %s (%d)\n", operation, rigerror(result), result);
        return 0;
    }
    return 1;
}

int main(int argc, char **argv)
{
    char *end;
    long seconds = 10;
    int status = 1;
    int opened = 0;
    uint32_t bytes = 0;
    FILE *wav = NULL;
    RIG *rig = NULL;
    rig_stream_t *stream = NULL;
    struct rig_stream_config *config = NULL;

    if (argc != 3 && argc != 4)
    {
        fprintf(stderr, "Usage: hamlib-rx HOST[:PORT] OUTPUT.wav [SECONDS=10, 1..3600]\n");
        return 1;
    }
    if (argc == 4)
    {
        errno = 0;
        seconds = strtol(argv[3], &end, 10);
        if (!*argv[3] || *end || errno || seconds < 1 || seconds > 3600)
        {
            fprintf(stderr, "SECONDS must be an integer in 1..3600\n");
            return 1;
        }
    }
    rig_set_debug(RIG_DEBUG_WARN);
    rig = rig_init(RIG_MODEL_NETRIGCTL);
    if (!rig)
    {
        fprintf(stderr, "Cannot initialize upstream Hamlib NET backend\n");
        goto cleanup;
    }
    hamlib_port_t *port = HAMLIB_RIGPORT(rig);
    if (strlen(argv[1]) >= sizeof(port->pathname))
    {
        fprintf(stderr, "Rig endpoint is too long\n");
        goto cleanup;
    }
    strcpy(port->pathname, argv[1]);
    if (!checked(rig_open(rig), "rig_open"))
    {
        goto cleanup;
    }
    opened = 1;
    config = rig_stream_config_alloc();
    if (!config)
    {
        fprintf(stderr, "Cannot allocate receive configuration\n");
        goto cleanup;
    }
    config->type = RIG_STREAM_TYPE_AUDIO_RX;
    config->format = RIG_STREAM_FORMAT_PCM_S16;
    config->sample_rate = 48000;
    config->channels = 1;
    config->require_native = RIG_STREAM_CONV_ALL;
    if (!checked(rig_stream_open(rig, config, &stream), "rig_stream_open"))
    {
        goto cleanup;
    }
    if (rig_stream_get_conversions(stream) != RIG_STREAM_CONV_NONE)
    {
        fprintf(stderr, "Server did not provide the required native stream\n");
        goto cleanup;
    }
    wav = fopen(argv[2], "wb");
    if (!wav || wav_write_header(wav, 48000, 1) != 0)
    {
        fprintf(stderr, "Cannot create WAV: %s\n", strerror(errno));
        goto cleanup;
    }
    printf("Native RX: PCM_S16 48000 Hz mono; conversions=0 (native stream)\n");
    const uint32_t target = (uint32_t)seconds * 48000 * 2;
    while (bytes < target)
    {
        uint8_t pcm[1920];
        size_t count = 0;
        const size_t remaining = target - bytes;
        const size_t capacity = remaining < sizeof(pcm) ? remaining : sizeof(pcm);
        if (!checked(rig_stream_read(rig, stream, pcm, capacity, &count, 1500, NULL),
                     "rig_stream_read"))
        {
            goto cleanup;
        }
        if (!count || count > capacity || (count & 1))
        {
            fprintf(stderr, "Invalid native PCM16 read size: %zu\n", count);
            goto cleanup;
        }
        if (fwrite(pcm, 1, count, wav) != count)
        {
            fprintf(stderr, "WAV write failed: %s\n", strerror(errno));
            goto cleanup;
        }
        bytes += count;
    }
    struct rig_stream_stats stats = {0};
    if (!checked(rig_stream_get_stats(rig, stream, &stats), "rig_stream_get_stats"))
    {
        goto cleanup;
    }
    if (stats.overruns || stats.underruns || stats.gaps || stats.link_loss ||
        stats.remote_overruns || stats.remote_underruns)
    {
        fprintf(stderr, "Capture has stream loss/overruns/underruns; inspect the source and network\n");
        goto cleanup;
    }
    status = 0;

cleanup:
    if (wav)
    {
        wav_finalize(wav, bytes);
        if (ferror(wav))
        {
            fprintf(stderr, "WAV finalization failed\n");
            status = 1;
        }
        if (fclose(wav) != 0)
        {
            fprintf(stderr, "WAV close failed: %s\n", strerror(errno));
            status = 1;
        }
    }
    if (stream && !checked(rig_stream_close(rig, stream), "rig_stream_close"))
    {
        status = 1;
    }
    if (config)
    {
        rig_stream_config_free(config);
    }
    if (opened && !checked(rig_close(rig), "rig_close"))
    {
        status = 1;
    }
    if (rig && !checked(rig_cleanup(rig), "rig_cleanup"))
    {
        status = 1;
    }
    if (status == 0)
    {
        printf("Captured %lu native frames to %s\n", (unsigned long)(bytes / 2), argv[2]);
    }
    else if (wav)
    {
        fprintf(stderr, "Capture failed; WAV may contain partial audio\n");
    }
    return status;
}
