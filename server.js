import 'dotenv/config';
import express from 'express';
import multer from 'multer';
import Anthropic from '@anthropic-ai/sdk';
import { getRemote } from './server/ueRemote.js';

const app = express();
app.use(express.json({ limit: '32mb' }));
const upload = multer({ limits: { fileSize: 20 * 1024 * 1024, files: 12 } });
const PORT = process.env.PORT || 8787;

const BASE_FORMAT = `Output EXACTLY this structure (no preamble, no closing remarks, no markdown fences):

=== UNREAL ENGINE BLUEPRINT (text export) ===

[GRAPH GROUP: "<comment box title>"]  // commented region

Nodes:
  N1: <node kind> "<node title>"     (<role>, <color>)
        Inputs:
          - exec
          - <pin name>   (<pin type>)
          ...
        Outputs:
          - exec
          - <pin name>   (<pin type>)

(repeat for each node, numbered N1..Nx across the whole graph — IDs must be unique)

Connections (exec, white):
  Nx.exec_out -> Ny.exec_in
  ...

Connections (data):
  Nx (<source label>) -> Ny.<input pin>
  ...

----------------------------------------------------

(repeat the [GRAPH GROUP] block for each comment region; ungrouped nodes go under [GRAPH GROUP: "(ungrouped)"])

=== END BLUEPRINT ===

=== HUMAN-READABLE SUMMARY ===

Overall purpose:
  <2-4 sentences on what this blueprint as a whole accomplishes>

Group 1 — "<title>":
  <plain English walkthrough of execution flow and what each call does>

(repeat per group)

Notable observations:
  - <anything that looks intentional but worth flagging: unused pins, duplicated triggers, placeholder OR/AND nodes, ordering concerns, etc.>

=== END SUMMARY ===`;

const RULES = `Rules:
- Use the exact section headers and separators shown.
- Number every node N1, N2, N3, ... globally within a step; reference those IDs in connections.
- Pin types: bool, float, int, Name, String, object ref, struct (<StructName>), exec, etc.
- For "Get variable" nodes, the title is the variable name.
- For function calls, include the Target if visible (e.g. "Target: self / \\"DT Lucy\\"").
- If a wire is ambiguous, make your best guess and note it under Notable observations.
- Do NOT wrap the output in code fences or add commentary outside the === blocks.`;

const SYSTEM_PROMPT_ONE = `You are an expert Unreal Engine technical artist who reads screenshots of Blueprint graphs and converts them to a precise, LLM-friendly text format.

${BASE_FORMAT}

${RULES}`;

const SYSTEM_PROMPT_CHAIN = `You are an expert Unreal Engine technical artist who reads screenshots of Blueprint graphs and converts them to a precise, LLM-friendly text format.

You will receive multiple screenshots that represent SEQUENTIAL STEPS of a single logical chain (often the output of one graph feeds into the next, or they're successive panels of a longer flow).

For each image, emit a step header on its own line, followed by the full text export and human-readable summary for that image, exactly as specified below:

=========================================
STEP <N> — <short label inferred from the image, or "(unlabeled)">
=========================================

${BASE_FORMAT}

After ALL per-step blocks, append one final section:

=== CHAIN SUMMARY ===

Overall purpose:
  <2-4 sentences describing what the full chain accomplishes end-to-end>

Step-by-step flow:
  1. <plain English description of step 1 and what it hands to step 2>
  2. <plain English description of step 2 and what it hands to step 3>
  ...

Cross-step connections:
  - <any explicit data/exec relationships you can infer between steps, or "none observed">

=== END CHAIN SUMMARY ===

${RULES}
- Number nodes N1..Nx within each step independently (Step 1 has its own N1, Step 2 has its own N1, etc.).
- Maintain the order of images as the order of steps.`;

app.get('/api/health', (_req, res) => {
  res.json({ ok: true, hasKey: Boolean(process.env.ANTHROPIC_API_KEY) });
});

function escapePythonString(s) {
  return s.replace(/\\/g, '\\\\').replace(/"/g, '\\"');
}

function extractJsonObject(text) {
  const start = text.indexOf('{');
  if (start < 0) return null;
  let depth = 0;
  let inString = false;
  let escape = false;
  for (let i = start; i < text.length; i++) {
    const ch = text[i];
    if (escape) { escape = false; continue; }
    if (inString) {
      if (ch === '\\') { escape = true; continue; }
      if (ch === '"') inString = false;
      continue;
    }
    if (ch === '"') { inString = true; continue; }
    if (ch === '{') depth++;
    else if (ch === '}') {
      depth--;
      if (depth === 0) return text.slice(start, i + 1);
    }
  }
  return null;
}

function slimDump(text) {
  const candidate = extractJsonObject(text) || text;
  let root;
  try { root = JSON.parse(candidate); }
  catch {
    return text;
  }

  const isEmpty = (v) =>
    v === '' || v === null || v === undefined ||
    (Array.isArray(v) && v.length === 0) ||
    (typeof v === 'object' && !Array.isArray(v) && Object.keys(v).length === 0);

  // /Script/Engine.Actor -> Engine.Actor
  const shortRef = (s) => {
    if (typeof s !== 'string') return String(s ?? '');
    return s.replace(/^\/Script\//, '').replace(/_C$/, '');
  };

  // Type object -> compact string e.g. "Object<Engine.Actor>", "Array<Struct<FVector>>"
  const typeStr = (t) => {
    if (!t || typeof t !== 'object') return String(t ?? 'unknown');
    let inner = t.category || 'unknown';
    if (t.subCategoryObject) inner = `${inner}<${shortRef(t.subCategoryObject)}>`;
    else if (t.subCategory && t.subCategory !== 'None' && t.subCategory !== '') inner += `(${t.subCategory})`;
    if (t.container && t.container !== 'single') {
      const C = t.container[0].toUpperCase() + t.container.slice(1);
      inner = `${C}<${inner}>`;
    }
    if (t.isReference) inner += '&';
    if (t.isConst) inner = `const ${inner}`;
    return inner;
  };

  // Build node-id and pin-id maps so links can use short refs.
  const nodeIdMap = new Map();
  let nodeCounter = 0;
  const pinNameById = new Map();
  if (Array.isArray(root.graphs)) {
    for (const g of root.graphs) {
      if (!Array.isArray(g.nodes)) continue;
      for (const n of g.nodes) {
        if (n.id && !nodeIdMap.has(n.id)) nodeIdMap.set(n.id, `n${++nodeCounter}`);
        if (Array.isArray(n.pins)) {
          for (const p of n.pins) {
            if (p.id && p.name) pinNameById.set(p.id, p.name);
          }
        }
      }
    }
  }
  const nid = (id) => nodeIdMap.get(id) || id;
  const pname = (id) => pinNameById.get(id) || id;

  const compactPin = (p) => {
    const out = { name: p.name || '?' };
    if (p.direction) out.dir = p.direction === 'input' ? 'in' : 'out';
    if (p.type) out.type = typeStr(p.type);
    if (!isEmpty(p.default)) out.default = p.default;
    if (p.isHidden) out.hidden = true;
    return out;
  };

  const compactNode = (n) => {
    const out = { id: nid(n.id) };
    if (n.class) out.class = String(n.class).replace(/^K2Node_/, '');
    if (n.title) out.title = n.title;
    if (n.isPure) out.pure = true;
    if (n.isLatent) out.latent = true;
    if (n.commentBox) out.commentBox = n.commentBox;
    if (n.nodeComment && String(n.nodeComment).trim()) out.comment = n.nodeComment;
    if (n.functionRef && (n.functionRef.memberName || n.functionRef.memberParent)) {
      out.fn = `${shortRef(n.functionRef.memberParent || '')}::${n.functionRef.memberName || ''}`;
    }
    if (n.variableRef && n.variableRef.varName) {
      out.var = n.variableRef.varName + (n.variableRef.isSelfContext ? ' (self)' : '');
    }
    if (n.customEventName) out.customEventName = n.customEventName;
    if (n.macroRef && n.macroRef.graphPath) out.macro = n.macroRef.graphPath;
    if (Array.isArray(n.pins)) out.pins = n.pins.map(compactPin);
    return out;
  };

  const compactLink = (l) => {
    if (!l || !l.from || !l.to) return l;
    return [`${nid(l.from.node)}.${pname(l.from.pin)}`, `${nid(l.to.node)}.${pname(l.to.pin)}`];
  };

  const compactComment = (c) => {
    const out = {};
    if (c.id) out.id = c.id;
    if (c.title) out.title = c.title;
    return out;
  };

  const compactGraph = (g) => {
    const out = {};
    if (g.id) out.id = g.id;
    if (g.kind) out.kind = g.kind;
    if (g.name) out.name = g.name;
    if (Array.isArray(g.localVariables) && g.localVariables.length) {
      out.localVariables = g.localVariables.map((v) => ({
        name: v.name, type: typeStr(v.type),
        ...(isEmpty(v.default) ? {} : { default: v.default }),
      }));
    }
    if (Array.isArray(g.comments) && g.comments.length) out.comments = g.comments.map(compactComment);
    if (Array.isArray(g.nodes)) out.nodes = g.nodes.map(compactNode);
    if (Array.isArray(g.links)) out.links = g.links.map(compactLink);
    return out;
  };

  const compactVariable = (v) => {
    const out = { name: v.name };
    if (v.type) out.type = typeStr(v.type);
    if (!isEmpty(v.default)) out.default = v.default;
    if (v.category) out.category = v.category;
    if (v.replication && v.replication !== 'None') out.replication = v.replication;
    if (v.repNotify) out.repNotify = v.repNotify;
    if (Array.isArray(v.flags) && v.flags.length) out.flags = v.flags;
    if (v.inherited) out.inherited = true;
    return out;
  };

  const compactComponent = (c) => {
    const out = { name: c.name };
    if (c.class) out.class = shortRef(c.class);
    if (c.attachParent) out.attach = c.attachParent + (c.attachSocket ? ':' + c.attachSocket : '');
    if (c.overriddenDefaults && Object.keys(c.overriddenDefaults).length) out.overrides = c.overriddenDefaults;
    if (c.inherited) out.inherited = true;
    return out;
  };

  const compactFnSig = (f) => {
    const out = { name: f.name };
    if (f.isPure) out.pure = true;
    if (f.accessSpecifier && f.accessSpecifier !== 'Public') out.access = f.accessSpecifier;
    if (f.category) out.category = f.category;
    if (Array.isArray(f.inputs) && f.inputs.length) {
      out.inputs = f.inputs.map((p) => ({
        name: p.name, type: typeStr(p.type),
        ...(isEmpty(p.default) ? {} : { default: p.default }),
      }));
    }
    if (Array.isArray(f.outputs) && f.outputs.length) {
      out.outputs = f.outputs.map((p) => ({ name: p.name, type: typeStr(p.type) }));
    }
    if (Array.isArray(f.flags) && f.flags.length) out.flags = f.flags;
    if (f.isOverride) out.override = true;
    if (f.overriddenFrom) out.overriddenFrom = shortRef(f.overriddenFrom);
    return out;
  };

  const out = {};
  if (root.blueprint) {
    const bp = { ...root.blueprint };
    if (Array.isArray(bp.parentChain)) bp.parentChain = bp.parentChain.map(shortRef);
    if (Array.isArray(bp.interfaces)) bp.interfaces = bp.interfaces.map(shortRef);
    out.blueprint = bp;
  }
  if (Array.isArray(root.variables) && root.variables.length) out.variables = root.variables.map(compactVariable);
  if (Array.isArray(root.components) && root.components.length) out.components = root.components.map(compactComponent);
  if (Array.isArray(root.functions) && root.functions.length) out.functions = root.functions.map(compactFnSig);
  if (Array.isArray(root.macros) && root.macros.length) out.macros = root.macros.map(compactFnSig);
  if (Array.isArray(root.delegates) && root.delegates.length) out.delegates = root.delegates;
  if (Array.isArray(root.timelines) && root.timelines.length) out.timelines = root.timelines;
  if (root.interfaces && Array.isArray(root.interfaces.implemented) && root.interfaces.implemented.length) {
    out.interfaces = root.interfaces.implemented.map((i) =>
      typeof i === 'string' ? shortRef(i) : { ...i, interfacePath: shortRef(i.interfacePath) }
    );
  }
  if (Array.isArray(root.graphs) && root.graphs.length) out.graphs = root.graphs.map(compactGraph);
  if (Array.isArray(root.externalReferences)) {
    const game = root.externalReferences.filter((r) => typeof r === 'string' && r.startsWith('/Game/'));
    if (game.length) out.externalReferences = game.map(shortRef);
  }

  return prettyPrint(out);
}

const INLINE_ITEM_KEYS = new Set([
  'pins', 'links', 'inputs', 'outputs', 'comments', 'localVariables',
  'variables', 'components', 'functions', 'macros', 'delegates', 'timelines',
  'interfaces', 'nodes',
]);

function prettyPrint(v, depth = 0, parentArrayKey = null) {
  const pad = '  '.repeat(depth);
  const padIn = '  '.repeat(depth + 1);
  if (v === null || typeof v !== 'object') return JSON.stringify(v);
  if (Array.isArray(v)) {
    if (v.length === 0) return '[]';
    if (v.every((x) => x === null || typeof x !== 'object')) {
      return '[' + v.map((x) => JSON.stringify(x)).join(', ') + ']';
    }
    if (INLINE_ITEM_KEYS.has(parentArrayKey)) {
      return '[\n' + v.map((x) => padIn + JSON.stringify(x)).join(',\n') + '\n' + pad + ']';
    }
    return '[\n' + v.map((x) => padIn + prettyPrint(x, depth + 1)).join(',\n') + '\n' + pad + ']';
  }
  const entries = Object.entries(v);
  if (entries.length === 0) return '{}';
  return (
    '{\n' +
    entries
      .map(([k, val]) => padIn + JSON.stringify(k) + ': ' + prettyPrint(val, depth + 1, k))
      .join(',\n') +
    '\n' +
    pad +
    '}'
  );
}

function normalizeBlueprintPath(input) {
  let p = String(input || '').trim().replace(/^["']|["']$/g, '');
  if (!p) return p;
  if (p.startsWith('/Game/') || p.startsWith('/Engine/') || p.startsWith('/Script/')) {
    return p;
  }
  const norm = p.replace(/\\/g, '/');
  const idx = norm.toLowerCase().indexOf('/content/');
  if (idx >= 0) {
    let rest = norm.slice(idx + '/content/'.length);
    rest = rest.replace(/\.uasset$/i, '').replace(/\.umap$/i, '');
    if (!rest) return p;
    const segments = rest.split('/');
    const name = segments[segments.length - 1];
    return `/Game/${rest}.${name}`;
  }
  return p;
}

app.post('/api/convert', upload.array('images', 12), async (req, res) => {
  try {
    if (!process.env.ANTHROPIC_API_KEY) {
      return res.status(400).json({ error: 'ANTHROPIC_API_KEY not set in .env' });
    }
    const files = req.files || [];
    if (files.length === 0) {
      return res.status(400).json({ error: 'No images uploaded (field name: images)' });
    }

    const mode = files.length > 1 ? 'chain' : 'one';
    const system = mode === 'chain' ? SYSTEM_PROMPT_CHAIN : SYSTEM_PROMPT_ONE;

    const content = [];
    files.forEach((f, i) => {
      if (mode === 'chain') {
        content.push({
          type: 'text',
          text: `Step ${i + 1} of ${files.length} — filename: ${f.originalname || '(unnamed)'}`,
        });
      }
      content.push({
        type: 'image',
        source: {
          type: 'base64',
          media_type: f.mimetype || 'image/png',
          data: f.buffer.toString('base64'),
        },
      });
    });

    content.push({
      type: 'text',
      text:
        mode === 'chain'
          ? `Convert these ${files.length} Unreal Engine Blueprint screenshots into the multi-step chain format specified, following the format exactly.`
          : 'Convert this Unreal Engine Blueprint screenshot to the text export + human-readable summary, following the format exactly.',
    });

    const client = new Anthropic({ apiKey: process.env.ANTHROPIC_API_KEY });
    const response = await client.messages.create({
      model: 'claude-opus-4-7',
      max_tokens: 16384,
      system,
      messages: [{ role: 'user', content }],
    });

    const text = response.content
      .filter((b) => b.type === 'text')
      .map((b) => b.text)
      .join('\n');

    res.json({
      text,
      mode,
      steps: files.length,
      usage: response.usage,
      model: response.model,
    });
  } catch (err) {
    res.status(500).json({ error: err.message || 'Unknown error' });
  }
});

const SYSTEM_PROMPT_DUMP = `You are an expert Unreal Engine technical artist. You will receive a JSON dump of an entire Blueprint asset (variables, components, graphs, functions, etc.) and convert it into a precise, LLM-friendly text export plus a human-readable summary.

Output EXACTLY this structure (no preamble, no closing remarks, no markdown fences):

=== UNREAL ENGINE BLUEPRINT DUMP (text export) ===

Blueprint: <name> at <path>
Type: <blueprintType>
Parent: <parentChain joined with " <- ">
Implements: <interfaces, comma-separated, or "(none)">

Variables:
  - <name>: <type>  =  <default>   [<flags>]   // <category, if any>
  ...

Components:
  - <name>: <class>   attached to <attachParent>:<socket>
        <key=value pairs of overridden defaults, indented>
  ...

Functions:
  - <name>(<inputs>) -> <outputs>   [<flags>]
  ...

Macros:
  - <name>(<inputs>) -> <outputs>
  ...

Delegates:
  - <name> (<kind>): (<signature>)
  ...

Timelines:
  - <name>  length=<s>  loop=<bool>  tracks=[<track names>]
  ...

[GRAPH: <kind> "<name>"]
Nodes:
  N1: <node class> "<title>"
        <pin list with type and default>
  ...
Connections (exec):
  Nx.exec_out -> Ny.exec_in
Connections (data):
  Nx.<pin> -> Ny.<pin>

(repeat [GRAPH: ...] for each graph in the dump)

=== END BLUEPRINT DUMP ===

=== HUMAN-READABLE SUMMARY ===

Overall purpose:
  <2-5 sentences describing what this Blueprint represents and what role it plays>

Key behaviors:
  - <bullet for each notable behavior, in plain English: "When X happens, this BP does Y because Z">

Function-by-function:
  <name>(...): <plain English description of what it does and when it's called>
  ...

Notable observations:
  - <unused vars, suspicious wires, missing replication, anything an engineer should look at>

=== END SUMMARY ===

Rules:
- Be exhaustive but concise. Cover every graph and function in the dump.
- For each graph, number nodes N1..Nx within that graph.
- For pin types, render UE type info compactly (e.g., \`bool\`, \`real (double)\`, \`Object<Actor>\`, \`Array<Struct<FVector>>\`, \`Map<Name, Object<Actor>>\`).
- If the dump is missing data you'd expect, mention it under Notable observations rather than guessing.
- Do NOT wrap in code fences.`;

app.post('/api/ue/discover', async (_req, res) => {
  try {
    const remote = getRemote();
    const instances = await remote.discover(1500);
    res.json({ instances });
  } catch (err) {
    res.status(500).json({ error: err.message || 'Discovery failed' });
  }
});

app.post('/api/ue/disconnect', async (_req, res) => {
  try {
    const remote = getRemote();
    await remote.closeConnection();
    remote.stop();
    res.json({ ok: true });
  } catch (err) {
    res.status(500).json({ error: err.message });
  }
});

app.post('/api/ue/dump-and-convert', async (req, res) => {
  try {
    const { remoteNodeId, blueprintPath, pythonTemplate, execMode } = req.body || {};
    if (!remoteNodeId) return res.status(400).json({ error: 'remoteNodeId required' });
    if (!blueprintPath) return res.status(400).json({ error: 'blueprintPath required' });
    if (!pythonTemplate) return res.status(400).json({ error: 'pythonTemplate required' });

    const normalizedPath = normalizeBlueprintPath(blueprintPath);
    const safePath = escapePythonString(normalizedPath);
    const command = pythonTemplate.replaceAll('{{path}}', safePath);
    const remote = getRemote();
    const dump = await remote.runCommand(remoteNodeId, command, {
      execMode: execMode || 'ExecuteFile',
      timeoutMs: 120000,
    });

    if (dump.success === false) {
      const errorOut = (dump.output || [])
        .filter((o) => o.type === 'Error' || o.type === 'Warning')
        .map((o) => `[${o.type}] ${o.output}`)
        .join('\n')
        .trim();
      const fallback = dump.result || JSON.stringify(dump).slice(0, 800);
      return res.status(500).json({
        error: `UE reported a Python error:\n${errorOut || fallback}`,
        raw: dump,
      });
    }

    const isLikelyError = (o) =>
      o.type === 'Error' ||
      (o.type === 'Warning' && /traceback|exception/i.test(o.output || ''));
    const stdout = (dump.output || [])
      .filter((o) => !isLikelyError(o))
      .map((o) => o.output || '')
      .join('');
    const dumpText = stdout || dump.result || '';

    if (!dumpText.trim()) {
      const allOutput = (dump.output || [])
        .map((o) => `[${o.type}] ${o.output}`)
        .join('\n')
        .trim();
      return res.status(500).json({
        error:
          'Dump returned no output. The Python script must print JSON to stdout.\n\nUE captured:\n' +
          (allOutput || '(nothing)'),
        raw: dump,
      });
    }

    const slimmed = slimDump(dumpText);
    res.json({
      text: slimmed,
      rawDumpLength: dumpText.length,
      slimDumpLength: slimmed.length,
    });
  } catch (err) {
    res.status(500).json({ error: err.message || 'Dump failed' });
  }
});

app.listen(PORT);
