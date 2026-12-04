#!/usr/bin/env node
// node-build.mjs – The spike's Node engine, run by run.mjs in a fresh process so the first build is really cold.
// Prints the result of spikeRun as JSON.
import { readFileSync } from 'node:fs';
import { spikeRun } from './measure.mjs';

const files = JSON.parse(readFileSync(0, 'utf8'));
process.stdout.write(JSON.stringify(await spikeRun(files)));
