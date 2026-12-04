import { describe, expect, it } from 'vitest';
import bundled from '../assets/catalog.json';
import { CatalogIndex, listItems, resolveParam } from './catalog';
import * as graph from './graph';
import { deriveSettings } from './settings';
import { deriveCards } from '../ui/dashboard/derive';
import { searchTypes } from '../ui/editor/add';
import type { ConfigDoc, NodeTypeDescriptor } from '../protocol/messages';

const catalog = new CatalogIndex(bundled as unknown as NodeTypeDescriptor[]);

function emptyDoc(): ConfigDoc {
  return graph.emptyConfig('t', 'T');
}

describe('dashboard controls', () => {
  it('split option lists as the firmware does: trimmed, at most eight, no empty last entry', () => {
    expect(listItems(' Eco ,Normal, Turbo')).toEqual(['Eco', 'Normal', 'Turbo']);
    expect(listItems('a,b,')).toEqual(['a', 'b']);
    expect(listItems('1,2,3,4,5,6,7,8,9')).toHaveLength(8);
    expect(listItems('')).toEqual([]);
  });

  it('turn the choice into a list of its options and give the slider its own range', () => {
    const choice = catalog.param('ctl_choice', 'value')!;
    expect(resolveParam(choice, { options: 'Low, High' })).toMatchObject({
      type: 'enum',
      options: [
        { v: 0, label: 'Low' },
        { v: 1, label: 'High' },
      ],
    });
    const slider = catalog.param('ctl_slider', 'value')!;
    expect(resolveParam(slider, { min: 10, max: 80, step: 5, unit: 'mm' })).toMatchObject({ min: 10, max: 80, step: 5, unit: 'mm' });
    const plain = catalog.param('levels', 'levels')!;
    expect(resolveParam(plain, {})).toBe(plain);
  });

  it('are pinned when added, show in Settings resolved, and get a card of their own', () => {
    let { doc } = graph.addNode(emptyDoc(), catalog, { type: 'ctl_choice', x: 0, y: 0 });
    ({ doc } = graph.addNode(doc, catalog, { type: 'ctl_button', x: 0, y: 200 }));
    expect(doc.settings).toEqual([{ node: 'ctl_choice', param: 'value' }]);
    const [field] = deriveSettings(doc, catalog).flatMap((g) => g.fields);
    expect(field).toMatchObject({ key: 'ctl_choice.value', value: 0, param: { type: 'enum' } });
    expect(field!.param.options!.map((o) => o.label)).toEqual(['Eco', 'Normal', 'Turbo']);
    const cards = deriveCards(doc, catalog, false);
    expect(cards.map((c) => [c.node, c.composite?.widget])).toEqual([
      ['ctl_choice', 'control'],
      ['ctl_button', 'control'],
    ]);
  });
});

describe('block search', () => {
  const find = (q: string, expert = false) => searchTypes(catalog, q, expert).map((d) => d.type);

  it('finds blocks by their search words, in English and German', () => {
    expect(find('wenn')).toEqual(expect.arrayContaining(['if_num', 'compare', 'select']));
    expect(find('merken')).toContain('remember');
    expect(find('blinken')).toContain('oscillator');
    expect(find('flip-flop')).toContain('toggle');
    expect(find('laufzeit')).toEqual(expect.arrayContaining(['timer', 'device']));
    expect(find('variable')).toEqual(expect.arrayContaining(['ctl_switch', 'const_bool', 'remember']));
    expect(find('if')).toEqual(expect.arrayContaining(['if_num', 'select', 'compare']));
  });

  it('still ranks a name match first', () => {
    expect(find('remember')[0]).toBe('remember');
    expect(find('if')[0]).toBe('if_num');
  });

  it('keeps expert blocks for Expert', () => {
    expect(find('pid')).not.toContain('pid');
    expect(find('pid', true)).toContain('pid');
  });
});
