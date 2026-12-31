#pragma once
#include <string>
void gt5p_clip_enable(bool on);     /* with "Record for a report"; GT5P_REPORT_VIDEO=0: never */
std::string gt5p_clip_mp4();        /* the last seconds as an MP4, or empty */
std::string gt5p_clip_state();      /* for report.txt */
