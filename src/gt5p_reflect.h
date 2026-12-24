#pragma once
/* Reflection cube faces over several frames (gt5p_reflect.cpp). */
void gt5p_reflect_init(void);
void gt5p_reflect_set_faces(int faces);   /* 1..6 per frame; 6 is the game's own */
void gt5p_reflect_rt_faces(int faces);    /* the same while rays draw the reflections (gt5p_rt_save.cpp) */
void gt5p_reflect_cap_faces(int faces);   /* automatic detail's cap over it (gt5p_autodetail.cpp) */
