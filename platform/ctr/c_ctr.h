/* c_ctr.h - internal interfaces of the 3DS platform layer (platform/ctr) */
#ifndef C_CTR_H
#define C_CTR_H

/* c_gfx.c */
int  ctr_gfx_init(void);
void ctr_gfx_present(void);
void ctr_gfx_set_stretch(int on);
int  ctr_gfx_tex_bytes(void);
void ctr_gfx_grab_screen(unsigned char *rgb400x240);
int  ctr_gfx_grab_right(unsigned char *rgb400x240);   /* the right eye as displayed; 0 = 3D was off */
void ctr_gfx_grab_bottom(unsigned char *rgb320x240);
void ctr_gfx_bottom_begin(void);
void ctr_gfx_bottom_end(void);
void ctr_gfx_release_bottom(void);
void ctr_gfx_end_open_frame(void);
extern int ctr_wideview;                   /* Display > Widescreen */
extern int ctr_bottom_owned;               /* citro3d draws the bottom screen: the text console must not print */
void ctr_gfx_take_stats(float *up_ms, float *grab_ms, float *draw_ms, int *uploads, int *draws);

/* c_audio.c */
int  ctr_audio_init(int new3ds);
void ctr_audio_exit(void);
int  ctr_audio_underruns(void);
void ctr_audio_record_start(void);         /* L+R+Y: record 8 s of the mix */
unsigned char *ctr_audio_record_take(int *len);

/* c_input.c */
void ctr_build_pad(unsigned k, int cpx, int cpy, int csx, int csy, OSContPad *pad);
const char *ctr_scheme_name(void);
extern int ctr_scheme;
extern int ctr_bottom_style;                /* SELECT: the touch-screen map's style */
extern int ctr_capture_req;                 /* L+R+SELECT: screenshot to the log relay */
extern int ctr_record_req;                  /* L+R+Y: audio to the log relay */

/* c_main.c */
extern int ctr_touch_down, ctr_touch_x, ctr_touch_y, ctr_touch_ui;
void ctr_launch_step(const char *msg);     /* launch.log: one line, file opened and closed each time */
extern int ctr_is_new3ds;
extern char ctr_root[];                    /* sdmc:/3ds/doom64mp */

/* c_lobby.c */
extern char ctr_notice[64];
extern int  ctr_notice_frames;
void ctr_net_ended(void);
int  ctr_lobby_searching(void);
const char *ctr_profile_name(void);       /* c_main.c */

/* c_main.c: where the game thread is, for the watchdog (a frozen picture with sound still playing) */
extern const char *volatile x_where;           /* i_platform.c */
#define ctr_where x_where
extern volatile int x_tics_read, x_dmas, x_decodes;
extern volatile int ctr_presented;
void ctr_start_watchdog(void);
void ctr_trace_init(void);                 /* c_trace.c */
void ctr_trace_dump(void);
void ctr_selfcheck(void);                  /* c_selfcheck.c: wipe and fog paths, logged at start-up */

/* c_netlog.c */
int  netlog_init(void);
void netlog_poll(void);
void netlog_write(const char *line);
void netlog_suspend(void);
void netlog_resume(void);                  /* after local wireless: listen again once Wi-Fi is back */
void netlog_exit(void);
void netlog_install_crash_handler(void);
int  netlog_send_blob(const char *name, const void *data, int size);
const char *netlog_address(void);          /* "a.b.c.d:5064", or NULL when not listening */

#endif
