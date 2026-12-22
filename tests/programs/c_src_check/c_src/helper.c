#include <math.h>
#include "helper.h"

double point_length(const struct point *p) { return hypot(p->x, p->y); }

static double freed;
void count_free(double x) { freed += x; }
