#ifndef LANE_TEXT_H
#define LANE_TEXT_H
void lane_print(char const *format,...) __attribute__((format(printf,1,2)));
void lane_line(char const *);
#endif
