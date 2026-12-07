// cg_smoothclients.h -- frame-rate independent smoothing of other players (cg_smoothClientsFPS)
#pragma once

// The share of the gap to its interpolated origin that a smoothed player's drawn
// origin closes this frame. perFrame is the stock fraction per drawn frame (0.5,
// 0.6 or 0.2). refFPS 0 returns perFrame: the stock code, whose lag behind a
// player moving at constant speed is one frame's motion at 0.5, so it depends
// on the viewer's frame rate. refFPS N gives the lag the stock code has at a
// steady N fps, at any frame rate, and exactly perFrame on a 1000/N ms frame.
float CG_SmoothClientsFactor( float perFrame, int frameMsec, int refFPS );
