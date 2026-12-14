/* Configuration channel on TCP 8083, opened by the SteamVR driver.
 * Exchanges profile/settings; sets HUB_FLAG_DRIVER while attached. */
#ifndef CONFIG_TCP_H
#define CONFIG_TCP_H
#ifdef __cplusplus
extern "C" {
#endif
#define CONFIG_TCP_PORT 8083
int config_tcp_start(void);
void config_tcp_stop(void);
#ifdef __cplusplus
}
#endif
#endif
