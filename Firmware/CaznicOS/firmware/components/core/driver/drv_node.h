// drv_node.h – A loaded driver as a node type `drv:<id>` (PLAN §5.4, §5.6): the shared node vtable with I/O hooks,
// the per-node state layout, and the hand-over of inputs (control task) and outputs (io task).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "driver/drv_exec.h"
#include "driver/drv_model.h"
#include "graph/node.h"
#include "services/screens.h"

// The adapter every driver node type uses (catalog_driver_t.vt).
extern const node_type_t g_drvNodeType;

// Bytes of per-node state for a driver model (catalog stateSize).
uint16_t drvNodeStateSize( const drv_model_t * t_m );

// The interpreter's view of a node's state (number slots, buffers, framebuffer, address).
void drvNodeInst( node_ctx_t * t_n, drv_inst_t * t_out );

// The driver model behind a node.
const drv_model_t * drvNodeModel( const node_ctx_t * t_n );

// What a display node shows (for the mirror), under the runtime lock. False if the node is no display.
bool drvNodeView( const node_ctx_t * t_n, scr_view_t * t_out );
