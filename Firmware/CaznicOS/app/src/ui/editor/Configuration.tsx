/**
 * The Configuration tab (PLAN §9.5): palette | canvas | inspector, problems along the bottom. One React Flow provider
 * spans all three so the palette and the add menu can place modules in canvas coordinates.
 */
import { ReactFlowProvider } from '@xyflow/react';
import '@xyflow/react/dist/base.css';
import s from './editor.module.css';
import { useStore } from '../../state/store';
import { Palette } from './Palette';
import { GraphCanvas } from './GraphCanvas';
import { Inspector } from './Inspector';
import { ProblemsBar } from './ProblemsBar';

export default function Configuration() {
  // A different configuration is a different canvas: its own viewport, no carried-over view state.
  const configId = useStore((st) => st.graph.doc.id);
  return (
    <ReactFlowProvider>
      <div className={s.configuration}>
        <Palette />
        <GraphCanvas key={configId} />
        <Inspector />
        <ProblemsBar />
      </div>
    </ReactFlowProvider>
  );
}
