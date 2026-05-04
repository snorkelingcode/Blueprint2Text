import { useEffect, useMemo, useRef, useState } from 'react';

const SOURCE_KINDS = [
  { id: 'image', label: 'Image', enabled: true },
  { id: 'dump', label: 'Dump', enabled: true },
  { id: 'trace', label: 'Trace', enabled: false },
];

const DEFAULT_PYTHON_TEMPLATE = `import unreal, json, os

# Path passed in from Node2Text (e.g. /Game/Characters/BP_Hero.BP_Hero):
path = "{{path}}"

cls = getattr(unreal, "BlueprintIntrospectionBFL", None)
if cls is None:
    matches = [n for n in dir(unreal) if "introspect" in n.lower() or "blueprintdump" in n.lower()]
    raise RuntimeError(
        "unreal.BlueprintIntrospectionBFL not found. "
        "Make sure the BFL is compiled into the editor and exposed to Python.\\n"
        f"Possibly relevant unreal.* names: {matches or '(none)'}"
    )

candidates = [
    "dump_blueprint_json_by_path",
    "dump_blueprint_json",
    "dump_blueprint_to_json",
    "dump_blueprint_by_path",
    "dump_blueprint",
]
fn_name = next((n for n in candidates if hasattr(cls, n)), None)
if fn_name is None:
    members = [m for m in dir(cls) if not m.startswith("_")]
    raise RuntimeError(
        "No dump method found on BlueprintIntrospectionBFL.\\n"
        "Mark your dumper UFUNCTION as BlueprintCallable | static, or update this script\\n"
        "to call the actual method. Members exposed to Python:\\n  - "
        + "\\n  - ".join(members)
    )

out_dir = unreal.Paths.project_saved_dir() + "BlueprintDumps"
result = getattr(cls, fn_name)(path, out_dir)

# The function may return a file path (we read it) or the JSON string directly.
if isinstance(result, str) and os.path.isfile(result):
    with open(result, "r", encoding="utf-8") as f:
        print(f.read())
else:
    print(result if isinstance(result, str) else json.dumps(result))
`;

const PYTHON_TEMPLATE_KEY = 'n2t.pythonTemplate.v3';

export default function App() {
  const [sourceKind, setSourceKind] = useState('image');
  const [mode, setMode] = useState('one'); // 'one' | 'chain'
  const [singleStep, setSingleStep] = useState(makeStep());
  const [chainSteps, setChainSteps] = useState([makeStep(), makeStep()]);

  const [result, setResult] = useState('');
  const [loading, setLoading] = useState(false);
  const [error, setError] = useState('');
  const [hasKey, setHasKey] = useState(true);
  const [copied, setCopied] = useState(false);
  const [sent, setSent] = useState(false);
  const [usage, setUsage] = useState(null);

  useEffect(() => {
    fetch('/api/health')
      .then((r) => r.json())
      .then((d) => setHasKey(Boolean(d.hasKey)))
      .catch(() => setHasKey(false));
  }, []);

  const activeFiles = useMemo(() => {
    if (mode === 'one') return singleStep.file ? [singleStep.file] : [];
    return chainSteps.map((s) => s.file).filter(Boolean);
  }, [mode, singleStep, chainSteps]);

  const canConvert = activeFiles.length > 0 && !loading && hasKey;

  function onPaste(e) {
    const items = e.clipboardData?.items || [];
    for (const it of items) {
      if (it.type.startsWith('image/')) {
        const f = it.getAsFile();
        if (mode === 'one') {
          setSingleStep(updateStepWithFile(singleStep, f));
        } else {
          // paste fills the first empty step, else appends
          const idx = chainSteps.findIndex((s) => !s.file);
          if (idx >= 0) {
            setChainSteps((prev) =>
              prev.map((s, i) => (i === idx ? updateStepWithFile(s, f) : s))
            );
          } else {
            setChainSteps((prev) => [...prev, updateStepWithFile(makeStep(), f)]);
          }
        }
        return;
      }
    }
  }

  async function convert() {
    if (!canConvert) return;
    setLoading(true);
    setError('');
    setResult('');
    setUsage(null);
    try {
      const fd = new FormData();
      activeFiles.forEach((f) => fd.append('images', f));
      const res = await fetch('/api/convert', { method: 'POST', body: fd });
      const data = await res.json();
      if (!res.ok) throw new Error(data.error || `HTTP ${res.status}`);
      setResult(data.text || '');
      setUsage(data.usage || null);
    } catch (e) {
      setError(e.message);
    } finally {
      setLoading(false);
    }
  }

  function clearAll() {
    setSingleStep(makeStep());
    setChainSteps([makeStep(), makeStep()]);
    setResult('');
    setError('');
    setUsage(null);
  }

  async function copy() {
    if (!result) return;
    await navigator.clipboard.writeText(result);
    setCopied(true);
    setTimeout(() => setCopied(false), 1400);
  }

  async function send() {
    if (!result) return;
    try {
      await navigator.clipboard.writeText(result);
    } catch {
      // ignore clipboard failures; we'll still open the tab
    }
    window.open('https://claude.ai/new', '_blank', 'noopener');
    setSent(true);
    setTimeout(() => setSent(false), 1800);
  }

  const lineCount = useMemo(() => (result ? result.split('\n').length : 0), [result]);

  return (
    <div className="app" onPaste={onPaste}>
      <header className="topbar">
        <div className="brand">
          <svg viewBox="0 0 24 24" width="22" height="22" aria-hidden="true">
            <path
              d="M4 6.5a2.5 2.5 0 1 1 5 0 2.5 2.5 0 0 1-5 0Zm11 11a2.5 2.5 0 1 1 5 0 2.5 2.5 0 0 1-5 0ZM9 6.5h6a4 4 0 0 1 4 4v3"
              fill="none"
              stroke="currentColor"
              strokeWidth="1.6"
              strokeLinecap="round"
              strokeLinejoin="round"
            />
          </svg>
          <div className="title">
            <span className="name">Node2Text</span>
            <span className="tag">Blueprint &rarr; LLM text</span>
          </div>
        </div>
        <div className="status">
          <span className={`pill ${hasKey ? 'ok' : 'bad'}`}>
            <span className="dot" />
            {hasKey ? 'API key configured' : 'API key missing'}
          </span>
        </div>
      </header>

      {!hasKey && (
        <div className="notice">
          Add <code>ANTHROPIC_API_KEY</code> to <code>.env</code> and restart the
          server to enable conversion.
        </div>
      )}

      <main className="grid">
        <section className="panel">
          <div className="panelHead">
            <div className="leftCluster">
              <SourceKindDropdown value={sourceKind} onChange={setSourceKind} />
              <span className="meta">
                {sourceKind === 'image'
                  ? mode === 'one'
                    ? singleStep.meta
                      ? `${singleStep.meta.width} × ${singleStep.meta.height} · ${formatBytes(singleStep.meta.size)}`
                      : ''
                    : `${chainSteps.filter((s) => s.file).length} / ${chainSteps.length} steps`
                  : ''}
              </span>
            </div>
            {sourceKind === 'image' && (
              <div className="tabs" role="tablist">
                <button
                  role="tab"
                  aria-selected={mode === 'one'}
                  className={`tab ${mode === 'one' ? 'active' : ''}`}
                  onClick={() => setMode('one')}
                >
                  One Chain
                </button>
                <button
                  role="tab"
                  aria-selected={mode === 'chain'}
                  className={`tab ${mode === 'chain' ? 'active' : ''}`}
                  onClick={() => setMode('chain')}
                >
                  Multi Chain
                </button>
              </div>
            )}
          </div>

          {sourceKind === 'dump' && (
            <div className="sourceBody">
              <DumpSource
                hasKey={hasKey}
                onResult={(text, u) => {
                  setResult(text);
                  setUsage(u || null);
                }}
                onClear={() => {
                  setResult('');
                  setUsage(null);
                }}
              />
            </div>
          )}

          {sourceKind === 'image' && (
            <>
              {mode === 'one' ? (
                <div className="sourceBody">
                  <StepDropper
                    step={singleStep}
                    onChange={setSingleStep}
                    showLabel={false}
                  />
                </div>
              ) : (
                <div className="sourceBody chain">
                  <div className="chainList">
                    {chainSteps.map((s, i) => (
                      <StepDropper
                        key={s.id}
                        step={s}
                        label={`Step ${i + 1}`}
                        showLabel
                        canRemove={chainSteps.length > 1}
                        onChange={(next) =>
                          setChainSteps((prev) => prev.map((p, j) => (j === i ? next : p)))
                        }
                        onRemove={() =>
                          setChainSteps((prev) => prev.filter((_, j) => j !== i))
                        }
                      />
                    ))}
                  </div>
                  <button
                    className="btn quiet addStep"
                    onClick={() => setChainSteps((prev) => [...prev, makeStep()])}
                  >
                    <svg viewBox="0 0 24 24" width="14" height="14" aria-hidden="true">
                      <path d="M12 5v14M5 12h14" stroke="currentColor" strokeWidth="2" strokeLinecap="round" />
                    </svg>
                    Add step
                  </button>
                </div>
              )}

              <div className="actions">
                <button className="btn primary" disabled={!canConvert} onClick={convert}>
                  {loading ? (
                    <>
                      <Spinner /> Converting
                    </>
                  ) : mode === 'chain' ? (
                    `Convert ${activeFiles.length || ''} ${pluralize(activeFiles.length, 'image', 'images')}`.trim()
                  ) : (
                    'Convert to text'
                  )}
                </button>
                {(activeFiles.length > 0 || result) && !loading && (
                  <button className="btn quiet" onClick={clearAll}>
                    Clear
                  </button>
                )}
              </div>

              {error && <div className="errorBox">{error}</div>}
            </>
          )}

        </section>

        <section className="panel">
          <div className="panelHead">
            <h2>Output</h2>
            <div className="rowRight">
              {usage && (
                <span className="meta">
                  {usage.input_tokens} in &middot; {usage.output_tokens} out
                </span>
              )}
              <button className="btn small" onClick={copy} disabled={!result}>
                {copied ? 'Copied' : 'Copy'}
              </button>
              <button
                className="btn small primary"
                onClick={send}
                disabled={!result}
                title="Copy and open claude.ai in a new tab"
              >
                {sent ? 'Sent' : 'Send'}
              </button>
            </div>
          </div>

          <div className="resultWrap">
            {result || loading ? (
              <div className="codeBox">
                <div className="gutter" aria-hidden="true">
                  {Array.from({ length: Math.max(lineCount, 1) }).map((_, i) => (
                    <div key={i}>{i + 1}</div>
                  ))}
                </div>
                <textarea
                  className="result"
                  value={result}
                  onChange={(e) => setResult(e.target.value)}
                  spellCheck={false}
                />
              </div>
            ) : (
              <div className="resultEmpty muted">
                The text export and human-readable summary will appear here.
              </div>
            )}
          </div>

          <div className="footnote muted">
            {result
              ? `${lineCount.toLocaleString()} lines · ${result.length.toLocaleString()} chars`
              : ' '}
          </div>
        </section>
      </main>

    </div>
  );
}

/* ---------- Step subcomponent ---------- */

function StepDropper({ step, label, showLabel, canRemove, onChange, onRemove }) {
  const ref = useRef(null);

  useEffect(() => {
    if (!step.file || step.meta) return;
    const img = new Image();
    img.onload = () => {
      onChange({
        ...step,
        meta: {
          name: step.file.name || 'pasted-image.png',
          size: step.file.size,
          width: img.naturalWidth,
          height: img.naturalHeight,
        },
      });
    };
    img.src = step.previewUrl;
  }, [step.file, step.previewUrl]); // eslint-disable-line react-hooks/exhaustive-deps

  function setFile(f) {
    if (!f) return;
    if (!f.type.startsWith('image/')) return;
    onChange(updateStepWithFile(step, f));
  }

  function clearFile() {
    if (step.previewUrl) URL.revokeObjectURL(step.previewUrl);
    onChange({ ...step, file: null, previewUrl: null, meta: null });
  }

  return (
    <div className={`stepCard ${step.file ? 'filled' : ''}`}>
      {showLabel && (
        <div className="stepHead">
          <span className="stepLabel">{label}</span>
          <div className="stepHeadRight">
            {step.meta && (
              <span className="meta dim">
                {step.meta.width} × {step.meta.height}
              </span>
            )}
            {canRemove && (
              <button
                type="button"
                className="iconBtn"
                onClick={onRemove}
                aria-label={`Remove ${label}`}
                title="Remove step"
              >
                <svg viewBox="0 0 24 24" width="14" height="14" aria-hidden="true">
                  <path d="M6 6l12 12M18 6L6 18" stroke="currentColor" strokeWidth="1.8" strokeLinecap="round" />
                </svg>
              </button>
            )}
          </div>
        </div>
      )}
      <div
        ref={ref}
        className={`drop ${step.file ? 'has-image' : ''}`}
        onDragOver={(e) => {
          e.preventDefault();
          ref.current?.classList.add('drag');
        }}
        onDragLeave={() => ref.current?.classList.remove('drag')}
        onDrop={(e) => {
          e.preventDefault();
          ref.current?.classList.remove('drag');
          setFile(e.dataTransfer.files?.[0]);
        }}
      >
        {step.previewUrl ? (
          <>
            <img src={step.previewUrl} alt={label || 'preview'} />
            <button type="button" className="overlayBtn" onClick={clearFile} title="Remove image">
              <svg viewBox="0 0 24 24" width="14" height="14" aria-hidden="true">
                <path d="M6 6l12 12M18 6L6 18" stroke="currentColor" strokeWidth="1.8" strokeLinecap="round" />
              </svg>
            </button>
          </>
        ) : (
          <div className="empty">
            <div className="emptyGlyph">
              <svg viewBox="0 0 24 24" width="24" height="24" aria-hidden="true">
                <path
                  d="M4 16.5V7a2 2 0 0 1 2-2h12a2 2 0 0 1 2 2v10a2 2 0 0 1-2 2H8.5L4 16.5Zm4-4 3-3 3 3 4-4"
                  fill="none"
                  stroke="currentColor"
                  strokeWidth="1.5"
                  strokeLinecap="round"
                  strokeLinejoin="round"
                />
              </svg>
            </div>
            <p className="lead">Drop an image</p>
            <p className="muted small">
              or paste with <kbd>Ctrl</kbd>+<kbd>V</kbd>
            </p>
            <label className="btn link">
              Choose a file
              <input
                type="file"
                accept="image/*"
                onChange={(e) => setFile(e.target.files?.[0])}
                hidden
              />
            </label>
          </div>
        )}
      </div>
    </div>
  );
}

function DumpSource({ hasKey, onResult, onClear }) {
  const [phase, setPhase] = useState('idle'); // idle | discovering | connected | dumping | error
  const [instances, setInstances] = useState([]);
  const [selectedNodeId, setSelectedNodeId] = useState(null);
  const [blueprintPath, setBlueprintPath] = useState('');
  const [pythonTemplate, setPythonTemplate] = useState(() => {
    try { return localStorage.getItem(PYTHON_TEMPLATE_KEY) || DEFAULT_PYTHON_TEMPLATE; }
    catch { return DEFAULT_PYTHON_TEMPLATE; }
  });
  const [showAdvanced, setShowAdvanced] = useState(false);
  const [error, setError] = useState('');

  useEffect(() => {
    try { localStorage.setItem(PYTHON_TEMPLATE_KEY, pythonTemplate); } catch {}
  }, [pythonTemplate]);

  async function connect() {
    setError('');
    setPhase('discovering');
    try {
      const res = await fetch('/api/ue/discover', { method: 'POST' });
      const data = await res.json();
      if (!res.ok) throw new Error(data.error || `HTTP ${res.status}`);
      const list = data.instances || [];
      setInstances(list);
      if (list.length === 0) {
        setError(
          'No Unreal editors found on the network. Make sure UE is running and Python Remote Execution is enabled (Editor Preferences → Plugins → Python → Enable Remote Execution).'
        );
        setPhase('idle');
      } else {
        setSelectedNodeId(list[0].nodeId);
        setPhase('connected');
      }
    } catch (e) {
      setError(e.message);
      setPhase('idle');
    }
  }

  async function disconnect() {
    try { await fetch('/api/ue/disconnect', { method: 'POST' }); } catch {}
    setInstances([]);
    setSelectedNodeId(null);
    setPhase('idle');
  }

  async function runDump() {
    if (!selectedNodeId || !blueprintPath.trim()) return;
    setError('');
    setPhase('dumping');
    onClear();
    try {
      const res = await fetch('/api/ue/dump-and-convert', {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({
          remoteNodeId: selectedNodeId,
          blueprintPath: blueprintPath.trim(),
          pythonTemplate,
          execMode: 'ExecuteFile',
        }),
      });
      const data = await res.json();
      if (!res.ok) throw new Error(data.error || `HTTP ${res.status}`);
      onResult(data.text || '', data.usage);
      setPhase('connected');
    } catch (e) {
      setError(e.message);
      setPhase('connected');
    }
  }

  return (
    <div className="dumpBody">
      {phase === 'idle' && (
        <div className="connectCard">
          <div className="connectGlyph">
            <svg viewBox="0 0 24 24" width="28" height="28" aria-hidden="true">
              <path
                d="M9 7H6a3 3 0 0 0-3 3v4a3 3 0 0 0 3 3h3M15 7h3a3 3 0 0 1 3 3v4a3 3 0 0 1-3 3h-3M8 12h8"
                fill="none"
                stroke="currentColor"
                strokeWidth="1.6"
                strokeLinecap="round"
                strokeLinejoin="round"
              />
            </svg>
          </div>
          <p className="lead">Connect to Unreal Editor</p>
          <p className="muted small connectHelp">
            Uses Python Remote Execution (multicast). Enable it in your editor first:
          </p>
          <code className="codePath">
            Editor Preferences → Python → Enable Remote Execution
          </code>
          <button className="btn primary" onClick={connect} disabled={!hasKey}>
            Connect
          </button>
        </div>
      )}

      {phase === 'discovering' && (
        <div className="connectCard">
          <Spinner />
          <p className="lead muted">Searching for editors…</p>
        </div>
      )}

      {(phase === 'connected' || phase === 'dumping') && (
        <div className="dumpForm">
          <div className="instanceRow">
            <span className="fieldLabel">Editor</span>
            <div className="instanceList">
              {instances.map((inst) => (
                <button
                  key={inst.nodeId}
                  className={`instancePill ${selectedNodeId === inst.nodeId ? 'active' : ''}`}
                  onClick={() => setSelectedNodeId(inst.nodeId)}
                  type="button"
                >
                  <span className="dot ok" />
                  <span className="instanceName">
                    {inst.projectName || '(unknown project)'}
                  </span>
                  <span className="instanceMeta">
                    {inst.engineVersion} · {inst.machineName}
                  </span>
                </button>
              ))}
              <button className="btn quiet small refresh" onClick={connect} type="button">
                Refresh
              </button>
              <button className="btn quiet small" onClick={disconnect} type="button">
                Disconnect
              </button>
            </div>
          </div>

          <label className="fieldRow">
            <span className="fieldLabel">Blueprint path</span>
            <input
              className="textInput"
              placeholder="/Game/Characters/BP_Hero.BP_Hero"
              value={blueprintPath}
              onChange={(e) => setBlueprintPath(e.target.value)}
              spellCheck={false}
              onKeyDown={(e) => {
                if (e.key === 'Enter' && phase !== 'dumping') runDump();
              }}
            />
          </label>

          <div className="advancedToggle">
            <button
              type="button"
              className="btn link"
              onClick={() => setShowAdvanced((v) => !v)}
            >
              <svg
                viewBox="0 0 24 24"
                width="12"
                height="12"
                aria-hidden="true"
                style={{ transform: showAdvanced ? 'rotate(90deg)' : 'rotate(0deg)', transition: 'transform .15s' }}
              >
                <path d="M9 6l6 6-6 6" fill="none" stroke="currentColor" strokeWidth="1.8" strokeLinecap="round" strokeLinejoin="round" />
              </svg>
              Python template
            </button>
            <span className="muted small">
              {`{{path}}`} is replaced with the Blueprint path. Stdout is sent to the LLM.
            </span>
            {showAdvanced && pythonTemplate !== DEFAULT_PYTHON_TEMPLATE && (
              <button
                type="button"
                className="btn link resetLink"
                onClick={() => setPythonTemplate(DEFAULT_PYTHON_TEMPLATE)}
                title="Replace your edits with the bundled default"
              >
                Reset to default
              </button>
            )}
          </div>

          {showAdvanced && (
            <textarea
              className="codeEditor"
              value={pythonTemplate}
              onChange={(e) => setPythonTemplate(e.target.value)}
              spellCheck={false}
              rows={12}
            />
          )}

          <div className="actions">
            <button
              className="btn primary"
              disabled={!selectedNodeId || !blueprintPath.trim() || phase === 'dumping' || !hasKey}
              onClick={runDump}
            >
              {phase === 'dumping' ? (
                <>
                  <Spinner /> Dumping
                </>
              ) : (
                'Dump'
              )}
            </button>
          </div>

          {error && <div className="errorBox">{error}</div>}
        </div>
      )}
    </div>
  );
}

function SourceKindDropdown({ value, onChange }) {
  const [open, setOpen] = useState(false);
  const wrapRef = useRef(null);
  const current = SOURCE_KINDS.find((k) => k.id === value) || SOURCE_KINDS[0];

  useEffect(() => {
    if (!open) return;
    function onDocClick(e) {
      if (!wrapRef.current?.contains(e.target)) setOpen(false);
    }
    function onKey(e) {
      if (e.key === 'Escape') setOpen(false);
    }
    document.addEventListener('mousedown', onDocClick);
    document.addEventListener('keydown', onKey);
    return () => {
      document.removeEventListener('mousedown', onDocClick);
      document.removeEventListener('keydown', onKey);
    };
  }, [open]);

  return (
    <div className={`dropdown ${open ? 'open' : ''}`} ref={wrapRef}>
      <button
        type="button"
        className="dropdownTrigger"
        aria-haspopup="listbox"
        aria-expanded={open}
        onClick={() => setOpen((v) => !v)}
      >
        <span className="dropdownValue">{current.label}</span>
        <svg viewBox="0 0 24 24" width="12" height="12" aria-hidden="true">
          <path
            d="M6 9l6 6 6-6"
            fill="none"
            stroke="currentColor"
            strokeWidth="1.8"
            strokeLinecap="round"
            strokeLinejoin="round"
          />
        </svg>
      </button>
      {open && (
        <div className="dropdownMenu" role="listbox">
          {SOURCE_KINDS.map((k) => (
            <button
              key={k.id}
              type="button"
              role="option"
              aria-selected={k.id === value}
              disabled={!k.enabled}
              className={`dropdownItem ${k.id === value ? 'selected' : ''} ${!k.enabled ? 'disabled' : ''}`}
              onClick={() => {
                if (!k.enabled) return;
                onChange(k.id);
                setOpen(false);
              }}
            >
              <span>{k.label}</span>
              {!k.enabled && <span className="badge">Soon</span>}
            </button>
          ))}
        </div>
      )}
    </div>
  );
}

function Spinner() {
  return (
    <svg className="spin" viewBox="0 0 24 24" width="14" height="14" aria-hidden="true">
      <circle cx="12" cy="12" r="9" fill="none" stroke="currentColor" strokeWidth="2.5" opacity="0.25" />
      <path d="M21 12a9 9 0 0 0-9-9" fill="none" stroke="currentColor" strokeWidth="2.5" strokeLinecap="round" />
    </svg>
  );
}

/* ---------- helpers ---------- */

function makeStep() {
  return { id: cryptoRandomId(), file: null, previewUrl: null, meta: null };
}

function updateStepWithFile(step, file) {
  if (step.previewUrl) URL.revokeObjectURL(step.previewUrl);
  return { ...step, file, previewUrl: URL.createObjectURL(file), meta: null };
}

function cryptoRandomId() {
  if (typeof crypto !== 'undefined' && crypto.randomUUID) return crypto.randomUUID();
  return Math.random().toString(36).slice(2);
}

function formatBytes(n) {
  if (!n) return '';
  if (n < 1024) return `${n} B`;
  if (n < 1024 * 1024) return `${(n / 1024).toFixed(1)} KB`;
  return `${(n / (1024 * 1024)).toFixed(2)} MB`;
}

function pluralize(n, s, p) {
  return n === 1 ? s : p;
}
