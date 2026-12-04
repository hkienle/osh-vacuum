// tasks.h – Starts the four FreeRTOS tasks of PLAN §3.4 and the control watchdog timer.
// Each task only calls one core step function at a fixed period; all logic lives in the core.
#pragma once

// Call after coreInit(): the step functions expect an initialised core. Aborts if a task cannot be created.
void tasksStart( void );
