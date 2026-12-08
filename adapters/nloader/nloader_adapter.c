#include "nlr.h"
#include "z63_fw_addrs.h"
#include "z63_platform.h"
#include "gcsv.h"

/*
 * NLoader (.nlb) foreground adapter for Z63-Ultra.
 * Demonstrates calling loader-agnostic core/ logic from NLoader's nlr_api.
 */
int32_t nlr_app_main(const struct nlr_api *api)
{
    char buf[256];
    z63_evr_gyro_raw_t sample = {{ 12, -34, 56, 0, 0, 0 }};
    int n_hdr, n_row;

    if (api == 0 || api->abi < 2u)
        return 1;

    api->ui_draw_text(0, 0, "Z63-Ultra (" Z63_FW_TAG ")");
    api->ui_present();

    n_hdr = z63_gcsv_format_header(buf, sizeof(buf), 1.0 / 90000.0, 0.001, 0.001);
    if (n_hdr > 0 && api->log) {
        api->log("z63ultra: gcsv hdr len=%d", n_hdr);
    }

    n_row = z63_gcsv_format_sample(buf, sizeof(buf), 90000ULL, &sample);
    if (n_row > 0 && api->ui_draw_text) {
        api->ui_draw_text(0, 20, buf);
        api->ui_present();
    }
    return 0;
}
