#ifndef POWER_H
#define POWER_H

#include <stdint.h>

void initPowerManagement();
bool updatePowerManagement(bool buttonActivity, bool motorActive, bool otaActive);
/** While true, standby sleep is inhibited (e.g. Web UI hardware setup wizard). */
void setSetupWizardActive(bool active);
bool isSetupWizardActive();

#endif  // POWER_H
