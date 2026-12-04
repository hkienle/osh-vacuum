import { TooltipLayer } from './ui/Tooltip';
import { useStore } from './store';
import { nav, openPinout, select } from './nav';
import { Start } from './shell/Start';
import { Header } from './shell/Header';
import { LogDrawer } from './shell/LogDrawer';
import { AskDock, useOpenAsk } from './shell/AskDock';
import { Toasts } from './shell/Toasts';
import { LivePanel } from './shell/LivePanel';
import { Board } from './board/Board';
import { ConnectorModal } from './board/ConnectorModal';
import { Briefing } from './ui/Briefing';
import { refsInText, testComp } from './board/model';
import { isConnector } from './board/pinout';
import { Inspector } from './inspect/Inspector';
import { Flows } from './flows/Flows';
import { Setup } from './setup/Setup';
import { useCheckCurrent } from './flows/Check';

export function App() {
  const link = useStore((s) => s.bk.link);
  const conn = useStore((s) => s.conn);
  const connected = conn === 'open' && link !== 'none';
  return (
    <>
      {connected ? <Main /> : <Start />}
      {connected && <ConnectorModal />}
      {connected && <Briefing />}
      <Toasts />
      <TooltipLayer />
    </>
  );
}

function Main() {
  const view = nav.use((v) => v.view);
  return (
    <div className="app">
      <Header />
      <main className="main">
        {view === 'board' && <BoardView />}
        {view === 'flows' && <Flows />}
        {view === 'setup' && <Setup />}
      </main>
      <LogDrawer />
    </div>
  );
}

/** Live list | board | inspector. A click selects a part for the inspector, a double click on a connector opens its pinout. */
function BoardView() {
  const sel = nav.use((v) => v.sel);
  const mark = testComp(useCheckCurrent());
  const ask = useOpenAsk();
  return (
    <div className="view-board">
      <LivePanel switchMarked={mark === 'sw'} />
      <div className="board-center">
        <Board
          sel={sel}
          onSelect={(c) => select(c)}
          onOpen={(c, ref) => {
            select(c);
            if (isConnector(ref)) openPinout(ref);
          }}
          marks={mark && mark !== 'sw' ? [mark] : []}
          markRefs={ask?.askWhere?.length ? ask.askWhere : refsInText(ask?.ask, ask?.askStep)}
        />
      </div>
      <div className="work">
        <Inspector />
        <AskDock />
      </div>
    </div>
  );
}
