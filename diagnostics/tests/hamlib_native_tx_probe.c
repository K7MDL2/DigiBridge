#include "hamlib/rig.h"
#include "hamlib/port.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <windows.h>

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
    if (argc != 2 || strncmp(argv[1], "127.0.0.1:", 10))
    {
        fprintf(stderr, "This mock-radio TX probe requires a loopback HOST:PORT\n");
        return 1;
    }
    rig_set_debug(RIG_DEBUG_WARN);
    RIG *rig = rig_init(RIG_MODEL_NETRIGCTL);
    rig_stream_t *rx = NULL, *tx = NULL;
    struct rig_stream_config *config = NULL;
    int status = 1, opened = 0;
    uint64_t rx_bytes = 0;
    if (!rig || strlen(argv[1]) >= sizeof(HAMLIB_RIGPORT(rig)->pathname))
    {
        fprintf(stderr, "Cannot initialize loopback native client\n");
        goto cleanup;
    }
    strcpy(HAMLIB_RIGPORT(rig)->pathname, argv[1]);
    if (!checked(rig_open(rig), "rig_open")) { goto cleanup; }
    opened = 1;
    config = rig_stream_config_alloc();
    if (!config) { fprintf(stderr, "Cannot allocate stream config\n"); goto cleanup; }
    config->type = RIG_STREAM_TYPE_AUDIO_RX;
    config->format = RIG_STREAM_FORMAT_PCM_S16;
    config->sample_rate = 48000;
    config->channels = 1;
    config->require_native = RIG_STREAM_CONV_ALL;
    if (!checked(rig_stream_open(rig, config, &rx), "RX open")) { goto cleanup; }
    config->type = RIG_STREAM_TYPE_AUDIO_TX;
    config->require_native = 0;
    if (!checked(rig_stream_open(rig, config, &tx), "TX open")) { goto cleanup; }
    if (rig_stream_get_conversions(tx) != RIG_STREAM_CONV_CHANNELS)
    {
        fprintf(stderr, "Expected explicit mono/stereo channel conversion\n");
        goto cleanup;
    }
    if (!checked(rig_set_ptt(rig, RIG_VFO_CURR, RIG_PTT_ON_DATA), "Mock PTT on")) { goto cleanup; }
    uint64_t frame = 0;
    ULONGLONG next = GetTickCount64();
    for (unsigned block = 0; block < 200; ++block)
    {
        int16_t pcm[480];
        for (unsigned i = 0; i < 480; ++i, ++frame)
        {
            pcm[i] = (int16_t)(0x1000 + frame % 4096);
        }
        size_t written = 0;
        if (!checked(rig_stream_write(rig, tx, pcm, sizeof(pcm), &written, 20, NULL), "TX write") ||
            written != sizeof(pcm))
        {
            fprintf(stderr, "Incomplete native TX write (%zu)\n", written);
            goto cleanup;
        }
        uint8_t input[1920];
        size_t count = 0;
        if (!checked(rig_stream_read(rig, rx, input, sizeof(input), &count, 1000, NULL), "Duplex RX read") ||
            !count || (count % 2))
        {
            fprintf(stderr, "Missing/invalid duplex RX audio\n");
            goto cleanup;
        }
        rx_bytes += count;
        next += 10;
        const ULONGLONG now = GetTickCount64();
        if (next > now) { Sleep((DWORD)(next - now)); }
    }
    int result;
    const ULONGLONG deadline = GetTickCount64() + 2000;
    do
    {
        result = rig_stream_drain(rig, tx, 20);
        if (result == -RIG_ETIMEOUT) { Sleep(20); }
    } while (result == -RIG_ETIMEOUT && GetTickCount64() < deadline);
    if (!checked(result, "TX drain")) { goto cleanup; }
    if (!checked(rig_stream_close(rig, tx), "TX close")) { tx = NULL; goto cleanup; }
    tx = NULL;
    ptt_t ptt = RIG_PTT_ON;
    if (!checked(rig_get_ptt(rig, RIG_VFO_CURR, &ptt), "Mock PTT read") || ptt != RIG_PTT_OFF)
    {
        fprintf(stderr, "Normal TX audio close did not request RX\n");
        goto cleanup;
    }
    printf("Native TX: frames=%llu conversions=CHANNELS duplex_rx_bytes=%llu; drain and normal RX release passed\n",
           (unsigned long long)frame, (unsigned long long)rx_bytes);
    status = 0;
cleanup:
    if (tx && !checked(rig_stream_close(rig, tx), "TX cleanup")) { status = 1; }
    if (rx && !checked(rig_stream_close(rig, rx), "RX cleanup")) { status = 1; }
    if (config) { rig_stream_config_free(config); }
    if (opened && !checked(rig_close(rig), "rig_close")) { status = 1; }
    if (rig && !checked(rig_cleanup(rig), "rig_cleanup")) { status = 1; }
    return status;
}
