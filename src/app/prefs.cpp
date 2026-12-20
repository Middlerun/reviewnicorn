#include "prefs.h"

Prefs &Prefs::shared() {
    static Prefs instance;
    return instance;
}
