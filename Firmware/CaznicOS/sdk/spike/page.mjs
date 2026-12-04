// page.mjs – The spike's browser page script: exposes spikeRun to the Playwright driver in run.mjs.
import { spikeRun } from './measure.mjs';

window.spikeRun = spikeRun;
window.spikeReady = true;
