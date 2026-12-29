// Bot2 human view (bot2_view.c): with bot_viewHuman 1 the view a Bot2 bot shows moves like a mouse, apart from the
// view its movement and aim work with.
#ifndef BOT2_VIEW_H
#define BOT2_VIEW_H

// Around the command's making: Begin hands the bot the view it last asked for, End works out the one to show and holds
// a shot or a throw that would miss it. Nothing with bot_viewHuman 0.
void Bot2_ViewBegin(int client);
void Bot2_ViewEnd(int client,usercmd_t *cmd);
// Around Pmove (Bot2_MoveBenchPmove, Bot2_MoveParityBeforePmove): it runs the asked view, then the shown one goes in.
void Bot2_ViewBeforeSearch(gentity_t *ent);
void Bot2_ViewBeforePmove(gentity_t *ent,const usercmd_t *cmd);
void Bot2_ViewAfterPmove(gentity_t *ent,const usercmd_t *cmd);
// The last command's figures for the tick log: the view shown, degrees still to turn, and what it looks at.
// Where the hand is, without the aim's error; 0 (and untouched) when the human view is off.
int Bot2_ViewHand(int client,vec3_t view);
void Bot2_ViewTick(int client,float *yaw,float *pitch,float *gap,const char **look);

#endif
