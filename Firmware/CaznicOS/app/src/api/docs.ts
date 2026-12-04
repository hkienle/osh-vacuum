/**
 * Reference documents bundled with the app for LLMs (MCP `drivers_guide`, resources). They are the repository's own
 * files, imported as text at build time, so the guide an AI reads is the same file contributors read.
 */
import { AppError } from '../protocol/errors';

export interface GuideSection {
  id: string;
  title: string;
  text: string;
}

// Globs instead of plain imports: the build keeps working (and says so clearly) if a document is renamed.
const files = {
  ...import.meta.glob<string>('../../../docs/DRIVERS.md', { query: '?raw', import: 'default' }),
  ...import.meta.glob<string>('../../../schema/*.schema.json', { query: '?raw', import: 'default' }),
};

async function readDoc(path: string): Promise<string> {
  const load = files[`../../../${path}`];
  if (!load) throw new AppError('not_found', `${path} is not bundled with this app`);
  return load();
}

/** The driver authoring guide (docs/DRIVERS.md), split at its "## " headings. */
export async function driverGuide(): Promise<GuideSection[]> {
  return splitSections(await readDoc('docs/DRIVERS.md'));
}

/** JSON Schema of the driver file format. */
export async function driverSchema(): Promise<unknown> {
  return JSON.parse(await readDoc('schema/driver-1.schema.json'));
}

/** JSON Schema of the configuration format. */
export async function configSchema(): Promise<unknown> {
  return JSON.parse(await readDoc('schema/config-1.schema.json'));
}

export function splitSections(markdown: string): GuideSection[] {
  const sections: GuideSection[] = [];
  let current: GuideSection = { id: 'intro', title: 'Introduction', text: '' };
  for (const line of markdown.split('\n')) {
    const heading = /^## (.+)$/.exec(line);
    if (heading) {
      if (current.text.trim()) sections.push(current);
      const title = heading[1]!.replace(/^\d+(\.\d+)*\s+/, '');
      current = { id: slug(title), title, text: '' };
    }
    current.text += line + '\n';
  }
  if (current.text.trim()) sections.push(current);
  return sections;
}

function slug(text: string): string {
  return text.toLowerCase().replace(/[^a-z0-9]+/g, '-').replace(/^-|-$/g, '');
}
