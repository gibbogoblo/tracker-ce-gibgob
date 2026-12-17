// Chord pads for the CANOPY chord machine: a port of the GibGob OS Chord Canopy
// (core/interface/gibgob/gibgobChords.h, gibgobChordList.h on the gibgob-os branch).
// A pad is { root (MIDI note), type (pool index), inv, voi, add, j6 (-1, or a J-6 set 0..99), key (J-6 key 0..11) }.
import { J6_SETS } from './j6.js';

export const PC = ['C', 'C#', 'D', 'D#', 'E', 'F', 'F#', 'G', 'G#', 'A', 'A#', 'B'];
const PC_FLAT = ['C', 'Db', 'D', 'Eb', 'E', 'F', 'F#', 'G', 'Ab', 'A', 'Bb', 'B'];
export const noteLabel = (m) => `${PC[((m % 12) + 12) % 12]}${Math.floor(m / 12) - 1}`;

// The pool of chord types. Triads double the root an octave up so every chord has at least four notes.
export const POOL = [
  ['Maj7', [0, 4, 7, 11]], ['Min7', [0, 3, 7, 10]], ['Dom7', [0, 4, 7, 10]], ['m7b5', [0, 3, 6, 10]],
  ['Dim7', [0, 3, 6, 9]], ['Maj6', [0, 4, 7, 9]], ['Min6', [0, 3, 7, 9]], ['7sus4', [0, 5, 7, 10]],
  ['Maj9', [0, 4, 7, 11, 14]], ['Min9', [0, 3, 7, 10, 14]], ['Dom9', [0, 4, 7, 10, 14]], ['add9', [0, 4, 7, 14]],
  ['m add9', [0, 3, 7, 14]], ['6/9', [0, 4, 7, 9, 14]], ['mMaj7', [0, 3, 7, 11]], ['Min11', [0, 3, 7, 10, 17]],
  ['Maj', [0, 4, 7, 12]], ['Min', [0, 3, 7, 12]], ['Sus2', [0, 2, 7, 12]], ['Sus4', [0, 5, 7, 12]],
  ['Dim', [0, 3, 6, 12]], ['Aug', [0, 4, 8, 12]],
  ['13', [0, 4, 10, 14, 21]], ['7#9', [0, 4, 7, 10, 15]], ['7b9', [0, 4, 7, 10, 13]], ['9sus4', [0, 5, 7, 10, 14]],
  ['Maj7#11', [0, 4, 7, 11, 18]], ['m6/9', [0, 3, 7, 9, 14]],
];
const SHORT = ['maj7', 'm7', '7', 'm7b5', 'dim7', '6', 'm6', '7sus4', 'maj9', 'm9', '9', 'add9', 'madd9', '6/9',
  'mMaj7', 'm11', '', 'm', 'sus2', 'sus4', 'dim', 'aug', '13', '7#9', '7b9', '9sus4', 'maj7#11', 'm6/9'];
export const VOICINGS = ['Close', 'Open', 'Drop 2', 'Bass +'];
// extra voices on top (FizzBox): the chord can grow past its 4-5 notes up to 8
export const THICKEN = ['OFF', '+1', '+2', '+3'];
export const MAX_NOTES = 8;
export const NPADS = 12;

export const newPad = (root = 48, type = 0) => ({ root, type, inv: 0, voi: 0, add: 0, j6: -1, key: 0 });

const j6Raw = (set, key) => J6_SETS[Math.max(0, Math.min(99, set))][2][((key % 12) + 12) % 12];

const sortNum = (a) => a.sort((x, y) => x - y);

// Builds the notes of a chord, lowest first (as buildChordNotes in gibgobChords.h), then thickens it.
export function padNotes(pad) {
  let notes;
  let voicing = pad.voi;
  if (pad.j6 >= 0) {
    // a J-6 chord keeps its listed voicing, moved so its lowest note is the root
    const raw = j6Raw(pad.j6, pad.key);
    const shift = pad.root - raw[0];
    notes = raw.map((n) => n + shift);
    voicing = 0;
  } else {
    const iv = POOL[pad.type >= 0 && pad.type < POOL.length ? pad.type : 0][1];
    notes = iv.map((x) => pad.root + x);
  }
  const n0 = notes.length;
  const inv = n0 > 0 ? pad.inv % n0 : 0;
  for (let i = 0; i < inv; i++) notes[i] += 12;
  sortNum(notes);
  if (voicing === 1) for (let i = 1; i < notes.length; i += 2) notes[i] += 12;
  else if (voicing === 2) { if (notes.length >= 3) notes[notes.length - 2] -= 12; } else if (voicing === 3) notes.push(pad.root - 12);
  sortNum(notes);
  // an inversion of a doubled root can land two notes on one pitch: lift the copy an octave
  for (let pass = 0; pass < MAX_NOTES; pass++) {
    let changed = false;
    for (let i = 1; i < notes.length; i++) if (notes[i] === notes[i - 1]) { notes[i] += 12; changed = true; }
    if (!changed) break;
    sortNum(notes);
  }
  // at least four voices: a 2- or 3-note J-6 chord gets its lowest note an octave down, then its top an octave up
  for (let k = 0; notes.length < 4 && k < 4; k++) {
    let x = k % 2 === 0 ? notes[0] - 12 : notes[notes.length - 1] + 12;
    while (notes.includes(x)) x += 12;
    notes.push(x);
    sortNum(notes);
  }
  // thicken: the top note an octave up, the root two octaves up, the fifth above the top
  const add = Math.max(0, Math.min(3, pad.add | 0));
  const top = notes[notes.length - 1];
  const extra = [top + 12, pad.root + 24, pad.root + 19];
  for (let k = 0; k < add; k++) {
    let x = extra[k];
    while (notes.includes(x)) x += 12;
    notes.push(x);
  }
  sortNum(notes);
  return notes.filter((x) => x >= 12 && x <= 120).slice(0, MAX_NOTES);
}

// a J-6 chord's listed name moved by `shift` semitones: every note name that starts the name or
// follows a "/" is transposed ("C#M9/C" up 2: "D#M9/D"); "#9" or "b5" are left alone
export function j6Name(set, key, shift) {
  const LET = { A: 9, B: 11, C: 0, D: 2, E: 4, F: 5, G: 7 };
  const s = J6_SETS[Math.max(0, Math.min(99, set))][1][((key % 12) + 12) % 12];
  let out = '';
  let noteNext = true;
  for (let i = 0; i < s.length; i++) {
    const c = s[i];
    if (noteNext && c >= 'A' && c <= 'G') {
      let pc = LET[c];
      if (s[i + 1] === '#') { pc++; i++; } else if (s[i + 1] === 'b') { pc--; i++; }
      out += PC[(((pc + shift) % 12) + 12) % 12];
      noteNext = false;
      continue;
    }
    noteNext = c === '/';
    out += c;
  }
  return out;
}

export function padName(pad) {
  if (pad.j6 >= 0) return j6Name(pad.j6, pad.key, pad.root - j6Raw(pad.j6, pad.key)[0]);
  return `${PC_FLAT[((pad.root % 12) + 12) % 12]}${SHORT[pad.type] ?? ''}`;
}
export const typeLabel = (pad) => (pad.j6 >= 0 ? `J-6 ${pad.j6 + 1}` : POOL[pad.type][0]);
export const j6Genre = (set) => J6_SETS[set][0];
export const J6_COUNT = J6_SETS.length;

// ---------- the chord list: ready-made progressions (voice-led), then the 100 J-6 sets ----------
const T = { Maj7: 0, Min7: 1, Dom7: 2, m7b5: 3, Maj6: 5, Min6: 6, Maj9: 8, Min9: 9, Dom9: 10, SixNine: 13, Min11: 15, Dom13: 22, Sharp9: 23, Flat9: 24, NineSus4: 25, Maj7s11: 26, Min69: 27 };
export const LIST_STYLES = ['Neo-soul', 'Jazz', 'City pop', 'J-jazz', 'J-6'];
export const PROGRESSIONS = [
  ['Soul ii-V-I', 0, [2, 7, 0, 9, 2, 7, 0, 0], [T.Min9, T.Dom13, T.Maj9, T.Flat9, T.Min9, T.NineSus4, T.Maj7, T.SixNine]],
  ['Velvet drift', 0, [0, 5, 4, 9, 2, 7, 4, 9], [T.Maj9, T.Maj9, T.Min9, T.Min9, T.Min9, T.NineSus4, T.Min7, T.Sharp9]],
  ['Gospel lift', 0, [5, 4, 9, 7, 0, 5, 5, 0], [T.Maj7, T.Sharp9, T.Min9, T.Min9, T.Dom13, T.Maj9, T.Min6, T.Maj9]],
  ['Minor soul', 0, [9, 2, 7, 0, 5, 11, 4, 9], [T.Min9, T.Min9, T.Dom13, T.Maj9, T.Maj7s11, T.m7b5, T.Flat9, T.Min9]],
  ['Jazz ii-V-I', 1, [2, 7, 0, 0, 4, 9, 2, 7], [T.Min7, T.Dom7, T.Maj7, T.Maj6, T.Min7, T.Dom7, T.Min7, T.Dom7]],
  ['Minor ii-V-i', 1, [11, 4, 9, 9, 2, 7, 0, 4], [T.m7b5, T.Flat9, T.Min9, T.Min6, T.Min9, T.Dom13, T.Maj7, T.Sharp9]],
  ['Turnaround', 1, [0, 9, 2, 7, 4, 9, 2, 7], [T.Maj7, T.Min7, T.Min7, T.Dom7, T.Min7, T.Dom7, T.Min7, T.Dom9]],
  ['Giant steps', 1, [0, 3, 8, 11, 4, 7, 0, 0], [T.Maj7, T.Dom7, T.Maj7, T.Dom7, T.Maj7, T.Dom7, T.Maj7, T.Maj9]],
  ['Modal', 1, [2, 4, 5, 7, 2, 3, 2, 7], [T.Min11, T.Min11, T.Maj7s11, T.NineSus4, T.Min11, T.Min11, T.Min11, T.NineSus4]],
  ['Royal road', 2, [5, 7, 4, 9, 5, 7, 0, 0], [T.Maj9, T.Dom13, T.Min9, T.Min9, T.Maj9, T.NineSus4, T.Maj9, T.SixNine]],
  ['Two of us', 2, [5, 4, 9, 7, 0, 5, 4, 9], [T.Maj7, T.Sharp9, T.Min9, T.Min9, T.Dom13, T.Maj7, T.Flat9, T.Min9]],
  ['Night drive', 2, [8, 10, 0, 9, 2, 7, 4, 9], [T.Maj9, T.Dom13, T.Maj9, T.Min9, T.Min9, T.Dom13, T.Min9, T.Flat9]],
  ['Anime outro', 2, [5, 7, 4, 9, 2, 4, 5, 7], [T.Maj7, T.Dom7, T.Min7, T.Min7, T.Min7, T.Min7, T.Maj7, T.NineSus4]],
  ['Kissa ii-V', 3, [2, 1, 0, 11, 4, 3, 2, 7], [T.Min9, T.Dom9, T.Maj9, T.Sharp9, T.Min9, T.Dom13, T.Min9, T.NineSus4]],
  ['Tokyo bossa', 3, [0, 9, 2, 7, 4, 9, 2, 1], [T.Maj9, T.Flat9, T.Min9, T.Dom13, T.Min7, T.Sharp9, T.Min9, T.Dom9]],
  ['Kyoto rain', 3, [5, 4, 2, 0, 5, 4, 9, 7], [T.Maj9, T.Min9, T.Min9, T.Maj9, T.Maj7s11, T.Min7, T.Min69, T.NineSus4]],
];
export const LIST_TOTAL = PROGRESSIONS.length + J6_SETS.length;

const shortName = (pc, type) => `${PC_FLAT[((pc % 12) + 12) % 12]}${SHORT[type]}`;

// a progression in `key`, voice-led: the first chord in close position around C3, each next one the
// inversion / voicing whose notes sit nearest the one before (kept in a warm middle register)
function progressionPads(idx, key) {
  const [, , roots, types] = PROGRESSIONS[idx];
  const out = [];
  let prev = null;
  for (let i = 0; i < 8; i++) {
    const pc = (key + (roots[i] % 12) + 12) % 12;
    let baseRoot = 48 + pc;
    if (baseRoot > 54) baseRoot -= 12;
    let best = { ...newPad(baseRoot, types[i]) };
    if (prev) {
      let bestCost = Infinity;
      const count = POOL[types[i]][1].length;
      for (let oct = -12; oct <= 12; oct += 12) {
        for (let inv = 0; inv < count; inv++) {
          for (let v = 0; v < 2; v++) {
            const c = { ...newPad(baseRoot + oct, types[i]), inv, voi: v ? 2 : 0 };
            const notes = padNotes(c);
            if (!notes.length || notes[0] < 40 || notes[notes.length - 1] > 79) continue;
            let cost = 0;
            for (const a of notes) {
              let d = 128;
              for (const b of prev) d = Math.min(d, Math.abs(a - b));
              cost += d * d;
            }
            cost += inv * 2 + v * 3;
            if (cost < bestCost) { bestCost = cost; best = c; }
          }
        }
      }
    }
    out.push(best);
    prev = padNotes(best);
  }
  return out;
}

// a J-6 set in `key`: how far it moves (C = as listed; the nearest way, -5 .. +6)
const j6KeyShift = (key) => { key = ((key % 12) + 12) % 12; return key <= 6 ? key : key - 12; };
// where a J-6 set's 12 key buttons land on the pads: white keys on 1-7, A# on 8, C# D# F# G# on 9-12
const J6_SLOT = [0, 8, 1, 9, 2, 3, 10, 4, 11, 5, 7, 6];
const J6_ORDER = [0, 2, 4, 5, 7, 9, 11, 10, 1, 3, 6, 8];

// one row of the list: { style, name, chords: "Dm9 G13 ..." }
export function listRow(idx, key) {
  if (idx < PROGRESSIONS.length) {
    const [name, style, roots, types] = PROGRESSIONS[idx];
    return { style, name, chords: roots.map((r, k) => shortName(key + r, types[k])).join(' ') };
  }
  const set = idx - PROGRESSIONS.length;
  return {
    style: 4,
    name: `${set + 1} ${J6_SETS[set][0]}`,
    chords: J6_ORDER.map((k) => j6Name(set, k, j6KeyShift(key))).join(' '),
  };
}

// the pads a list row puts down: [slot, pad] pairs (a progression: 1-8; a J-6 set: all 12)
export function listPads(idx, key) {
  if (idx < PROGRESSIONS.length) return progressionPads(idx, key).map((p, i) => [i, p]);
  const set = idx - PROGRESSIONS.length;
  const shift = j6KeyShift(key);
  return Array.from({ length: 12 }, (_, k) => {
    const raw = j6Raw(set, k);
    return [J6_SLOT[k], { ...newPad(raw[0] + shift, 0), j6: set, key: k }];
  });
}

// default pads for a new chord machine: J-6 set 13 (Jazz Min) in A, dark enough for jungle and dnb
export function defaultPads(key = 9) {
  const pads = Array.from({ length: NPADS }, () => newPad());
  for (const [slot, p] of listPads(PROGRESSIONS.length + 12, key)) pads[slot] = p;
  return pads;
}

// voice count shown on a pad
export const padVoices = (pad) => padNotes(pad).length;
