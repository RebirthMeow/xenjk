#ifndef BOT2_PRESENT_H
#define BOT2_PRESENT_H

// bot_smoothShow: see bot2_present.c.
void Bot2_PresentUpdate(void);
void Bot2_PresentBegin(void);
void Bot2_PresentEnd(void);
qboolean Bot2_PresentAt(int clientNum,vec3_t origin,float *yaw);
#endif
