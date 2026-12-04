import { describe, expect, it } from 'vitest';
import bundled from '../assets/catalog.json';
import { CatalogIndex } from './catalog';
import * as graph from './graph';
import { validateConfig } from './validate';
import { bodyDropPort, breaksLoops, groupMembers, landingInput, linksHiddenBy, mismatchText, previousFits, replacedLink, wouldLoop } from './wiring';
import type { ConfigDoc, NodeTypeDescriptor } from '../protocol/messages';

const catalog = new CatalogIndex(bundled as unknown as NodeTypeDescriptor[]);
const ref = (text: string) => {
  const [node, port] = text.split('.') as [string, string];
  return { node, port };
};

/** A document with the given modules (id → type) and links. */
function docOf(nodes: Record<string, string>, links: [string, string][] = [], params: Record<string, Record<string, unknown>> = {}): ConfigDoc {
  return {
    ...graph.emptyConfig('t', 'T'),
    nodes: Object.entries(nodes).map(([id, type], i) => ({ id, type, ui: { x: i * 300, y: 0 }, ...(params[id] ? { params: params[id] as never } : {}) })),
    links,
  };
}

describe('collecting inputs', () => {
  it('group the eight inputs of Logic and of Sum / Min / Max', () => {
    expect(groupMembers(catalog.get('logic')!, 'c').map((p) => p.id)).toEqual(['a', 'b', 'c', 'd', 'e', 'f', 'g', 'h']);
    expect(groupMembers(catalog.get('aggregate')!, 'v1')).toHaveLength(8);
    expect(groupMembers(catalog.get('math')!, 'a')).toEqual([]);
  });

  it('take a wire dropped on a taken input at their next free input, and replace only when full', () => {
    let doc = docOf({ x: 'const_bool', y: 'const_bool', l: 'logic' }, [['x.out', 'l.a']]);
    expect(landingInput(doc, catalog, ref('l.a'))).toEqual(ref('l.b'));
    expect(replacedLink(doc, catalog, ref('l.a'))).toBeNull();
    for (const port of ['b', 'c', 'd', 'e', 'f', 'g', 'h']) doc = graph.connect(doc, ref('x.out'), ref(`l.${port}`));
    expect(landingInput(doc, catalog, ref('l.a'))).toEqual(ref('l.a'));
    expect(replacedLink(doc, catalog, ref('l.a'))).toEqual(['x.out', 'l.a']);
  });

  it('a plain input is replaced', () => {
    const doc = docOf({ c: 'const_num', d: 'const_num', m: 'math' }, [['c.out', 'm.a']]);
    expect(landingInput(doc, catalog, ref('m.a'))).toEqual(ref('m.a'));
    expect(replacedLink(doc, catalog, ref('m.a'))).toEqual(['c.out', 'm.a']);
  });
});

describe('a wire dropped on a module', () => {
  it('goes to its first free input that fits, or its first output that fits', () => {
    const doc = docOf({ c: 'const_num', m: 'math', b: 'const_bool' }, [['c.out', 'm.a']]);
    expect(bodyDropPort(doc, catalog, 'm', { type: 'num', side: 'source', node: 'b' }, false)).toEqual(ref('m.b'));
    expect(bodyDropPort(doc, catalog, 'm', { type: 'num', side: 'target', node: 'x' }, false)).toEqual(ref('m.out'));
    expect(bodyDropPort(doc, catalog, 'b', { type: 'num', side: 'source', node: 'c' }, false)).toBeNull(); // no inputs
    expect(bodyDropPort(doc, catalog, 'm', { type: 'num', side: 'source', node: 'm' }, false)).toBeNull(); // itself
  });
});

describe('feedback loops', () => {
  it('are found through any path, and a unit delay breaks them', () => {
    const doc = docOf({ a: 'math', b: 'math', p: 'previous', r: 'remember' }, [['a.out', 'b.a']]);
    expect(wouldLoop(doc, catalog, ref('b.out'), ref('a.a'))).toBe(true);
    expect(wouldLoop(doc, catalog, ref('a.out'), ref('a.b'))).toBe(true); // a module into itself
    expect(wouldLoop(doc, catalog, ref('a.out'), ref('b.b'))).toBe(false);
    const viaPrevious = graph.connect(graph.connect(doc, ref('b.out'), ref('p.in')), ref('p.out'), ref('a.a'));
    expect(validateConfig(viaPrevious, catalog).some((p) => p.rule === 'cycle')).toBe(false);
    const viaRemember = graph.connect(graph.connect(doc, ref('b.out'), ref('r.in')), ref('r.out'), ref('a.a'));
    expect(breaksLoops(catalog, 'remember')).toBe(true);
    expect(validateConfig(viaRemember, catalog).some((p) => p.rule === 'cycle')).toBe(false);
    expect(wouldLoop(graph.connect(doc, ref('b.out'), ref('r.in')), catalog, ref('r.out'), ref('a.a'))).toBe(false);
  });

  it('can be closed through a new Previous value in one step when the types allow it', () => {
    const doc = docOf({ a: 'math', b: 'math' }, [['a.out', 'b.a']]);
    const { doc: next, id } = graph.connectThroughPrevious(doc, catalog, { from: ref('b.out'), to: ref('a.a'), x: 0, y: 0 });
    expect(graph.findNode(next, id)?.type).toBe('previous');
    expect(next.links).toEqual(expect.arrayContaining([['b.out', `${id}.in`], [`${id}.out`, 'a.a']]));
    expect(validateConfig(next, catalog).some((p) => p.rule === 'cycle')).toBe(false);
    expect(previousFits('bool', 'bool')).toBe(true);
    expect(previousFits('color', 'color')).toBe(false);
  });
});

describe('putting a module into a wire', () => {
  it('uses its first free fitting input and output, and refuses one that does not fit', () => {
    const doc = docOf({ c: 'const_num', m: 'motor', s: 'smooth', t: 'const_text' }, [['c.out', 'm.speed']]);
    const next = graph.insertNodeInto(doc, catalog, { node: 's', from: ref('c.out'), to: ref('m.speed'), at: { x: 5, y: 6 } });
    expect(next.links).toEqual(expect.arrayContaining([['c.out', 's.in'], ['s.out', 'm.speed']]));
    expect(next.links).not.toContainEqual(['c.out', 'm.speed']);
    expect(graph.findNode(next, 's')?.ui).toMatchObject({ x: 5, y: 6 });
    expect(() => graph.insertNodeInto(doc, catalog, { node: 't', from: ref('c.out'), to: ref('m.speed') })).toThrow();
  });
});

describe('a parameter change that hides wired ports', () => {
  it('names the links of the ports it hides', () => {
    const doc = docOf({ c: 'const_num', i: 'if_num' }, [['c.out', 'i.v3']], { i: { count: 3 } });
    expect(linksHiddenBy(doc, catalog, 'i', { count: 2 })).toEqual([['c.out', 'i.v3']]);
    expect(linksHiddenBy(doc, catalog, 'i', { count: 4 })).toEqual([]);
  });
});

describe('a type that does not fit', () => {
  it('says which types fit', () => {
    expect(mismatchText({ type: 'color', side: 'source' }, 'num')).toBe('Color does not go into number: a color output only goes into color inputs.');
    expect(mismatchText({ type: 'num', side: 'target' }, 'text')).toBe('Text does not go into number: a number input only takes number and on/off outputs.');
  });
});
