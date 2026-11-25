/**
 * Trazas con uPlot, en dos modos:
 * - live: búfer de 60 s alimentado por la telemetría; se dibuja la ventana elegida.
 * - replay: una sesión guardada completa (historial); zoom siempre activo, cabezal de
 *   reproducción y cursor que informa el tiempo para sincronizar la escena.
 *
 * - Un gráfico por magnitud (nunca dos ejes y): ángulo, velocidad angular, control, ruedas.
 * - Búfer circular de 60 s (3000 tramas a 50 Hz); se dibuja la ventana elegida.
 * - Cursor sincronizado entre gráficos. En pausa: arrastrar acerca todos a la vez,
 *   doble clic vuelve a la ventana.
 * - Marcas verticales en los eventos (cambios de parámetros, parada, reinicio), en el
 *   tiempo del robot en que ocurrieron.
 * - Colores de las series por orden fijo (--series-1..5, ver tokens.css); los
 *   gráficos se reconstruyen al cambiar el tema.
 * - Leyenda propia sobre cada gráfico: muestra de la línea (color y trazo), nombre y
 *   valor (el último, o el del cursor). Un clic muestra u oculta la serie.
 * - Los gráficos por defecto son los de la telemetría del control (PLOTS); la pestaña
 *   Motores pasa los suyos (opción `plots`) con otras claves de trama.
 */
import uPlot from 'uplot';
import 'uplot/dist/uPlot.min.css';
import type { FrameKey } from '../core/protocol';
import { cssVar } from '../ui/theme';

export interface SeriesDef {
  key: FrameKey | string;
  label: string;
  slot: 1 | 2 | 3 | 4 | 5;
  dash?: number[];
  show?: boolean;
  decimals: number;
}
export interface PlotDef {
  id: string;
  title: string;
  unit: string;
  series: SeriesDef[];
}

export const PLOTS: PlotDef[] = [
  {
    id: 'ang', title: 'Ángulo', unit: '°',
    series: [
      { key: 'ang', label: 'θ', slot: 1, decimals: 2 },
      { key: 'ref', label: 'θ ref', slot: 2, dash: [6, 4], decimals: 2 },
    ],
  },
  {
    id: 'w', title: 'Velocidad angular', unit: '°/s',
    series: [{ key: 'w', label: 'ω', slot: 1, decimals: 1 }],
  },
  {
    id: 'u', title: 'Control', unit: 'PWM',
    series: [
      // Con StateFeedback: u = PWM de la rueda derecha y «u motor / izq.» = PWM de la izquierda
      { key: 'pwm', label: 'u', slot: 1, decimals: 1 },
      { key: 'pwmM', label: 'u motor / izq.', slot: 2, dash: [5, 3], show: false, decimals: 1 },
      { key: 'uP', label: 'P', slot: 3, decimals: 1 },
      { key: 'uI', label: 'I', slot: 4, show: false, decimals: 1 },
      { key: 'uD', label: 'D', slot: 5, decimals: 1 },
      { key: 'uF', label: 'prealim.', slot: 3, dash: [2, 3], show: false, decimals: 1 },
    ],
  },
  {
    id: 'rpm', title: 'Ruedas', unit: 'RPM',
    series: [
      { key: 'rpmR', label: 'derecha', slot: 1, decimals: 1 },
      { key: 'rpmL', label: 'izquierda', slot: 2, decimals: 1 },
      { key: 'rr', label: 'deseada', slot: 3, dash: [6, 4], decimals: 1 },
    ],
  },
  {
    id: 'pos', title: 'Posición', unit: 'cm',
    series: [
      { key: 'x', label: 'x', slot: 1, decimals: 1 },
      { key: 'xr', label: 'x ref', slot: 2, dash: [6, 4], decimals: 1 },
    ],
  },
  {
    id: 'line', title: 'Línea', unit: 'mm',
    series: [{ key: 'le', label: 'e (+ derecha)', slot: 1, decimals: 1 }],
  },
  {
    id: 'yaw', title: 'Rumbo', unit: '°',
    series: [
      { key: 'psi', label: 'ψ', slot: 1, decimals: 1 },
      { key: 'psir', label: 'ψ ref', slot: 2, dash: [6, 4], decimals: 1 },
    ],
  },
];

const RATE_HZ = 50;
const MAX_SECONDS = 60;

interface Marker {
  t: number; // s, tiempo del robot
  label: string;
}

type Col = (number | null)[];

export interface TracesOptions {
  mode?: 'live' | 'replay';
  /** Gráficos a dibujar (por defecto, los de la telemetría del control). */
  plots?: PlotDef[];
  /** Grupo de cursores sincronizados (por defecto según el modo). */
  syncKey?: string;
  /** Cursor sobre los gráficos: tiempo [s] bajo el cursor, o null al salir. */
  onCursor?: (t: number | null) => void;
}

/** En pantallas medianas y grandes los gráficos se reparten el alto disponible. */
const fitsHeight = () => matchMedia('(min-width: 701px)').matches;

export class Traces {
  windowS = 10;
  private paused = false;
  private readonly replay: boolean;
  private onCursor?: (t: number | null) => void;
  private zoom: { min: number; max: number } | null = null;
  private playhead: number | null = null;
  private t: number[] = [];
  private readonly plots: PlotDef[];
  private readonly syncKey: string;
  private readonly capacity = RATE_HZ * MAX_SECONDS;
  private cols = new Map<string, Col>();
  private markers: Marker[] = [];
  private charts: { def: PlotDef; u: uPlot; host: HTMLElement; values: HTMLElement[] }[] = [];
  private visibility = new Map<string, boolean>();
  private frameReq = 0;

  constructor(private root: HTMLElement, opts: TracesOptions = {}) {
    this.replay = opts.mode === 'replay';
    this.onCursor = opts.onCursor;
    this.plots = opts.plots ?? PLOTS;
    this.syncKey = opts.syncKey ?? (this.replay ? 'historial' : 'trazas');
    this.paused = this.replay;
    for (const p of this.plots) for (const s of p.series) {
      this.cols.set(s.key, []);
      this.visibility.set(s.key, s.show !== false);
    }
    this.build();
    new ResizeObserver(() => this.resize()).observe(root);
    document.addEventListener('themechange', () => this.build());
  }

  // ------------------------------------------------------------ datos
  /** Tramas con su tiempo `t` [ms]; cada serie toma el campo de su clave. */
  push<F extends { t: number }>(frames: F[]) {
    for (const f of frames) {
      this.t.push(f.t / 1000);
      for (const [key, col] of this.cols) {
        const v = (f as unknown as Record<string, unknown>)[key];
        col.push(typeof v === 'number' ? v : null);
      }
    }
    if (this.t.length > this.capacity + 250) {
      const cut = this.t.length - this.capacity;
      this.t.splice(0, cut);
      for (const col of this.cols.values()) col.splice(0, cut);
      this.markers = this.markers.filter((m) => m.t >= this.t[0]);
    }
    this.schedule();
  }

  /** Nueva sesión: el tiempo del robot vuelve a empezar. */
  reset() {
    this.t = [];
    for (const col of this.cols.values()) col.length = 0;
    this.markers = [];
    this.zoom = null;
    this.playhead = null;
    this.schedule(true);
  }

  /** Modo replay: carga una sesión completa. `t` en s; columnas por clave de trama. */
  load(t: number[], cols: Partial<Record<string, Col>>) {
    this.t = t;
    for (const key of this.cols.keys()) this.cols.set(key, cols[key] ?? t.map(() => null));
    this.markers = [];
    this.zoom = null;
    this.playhead = null;
    this.schedule(true);
  }

  /** Modo replay: línea vertical en el instante que muestra la escena. */
  setPlayhead(t: number | null) {
    this.playhead = t;
    for (const { u } of this.charts) u.redraw(false);
  }

  addMarker(tMs: number, label: string) {
    this.markers.push({ t: tMs / 1000, label });
    this.schedule(true);
  }

  setWindow(seconds: number) {
    this.windowS = seconds;
    this.schedule(true);
  }

  setPaused(p: boolean) {
    this.paused = p;
    if (!p) this.schedule(true);
  }

  // ------------------------------------------------------------ dibujo
  private schedule(force = false) {
    if ((this.paused && !force) || this.frameReq) return;
    this.frameReq = requestAnimationFrame(() => {
      this.frameReq = 0;
      this.render();
    });
  }

  private render() {
    const n = this.t.length;
    let tMax = n ? this.t[n - 1] : this.windowS;
    let tMin = tMax - this.windowS;
    if (this.replay) {
      tMin = this.zoom?.min ?? (n ? this.t[0] : 0);
      tMax = this.zoom?.max ?? (n ? this.t[n - 1] : 1);
      if (tMax <= tMin) tMax = tMin + 1;
    }
    // búsqueda binaria del primer punto dentro de la ventana
    let lo = 0;
    let hi = n;
    while (lo < hi) {
      const mid = (lo + hi) >> 1;
      if (this.t[mid] < tMin) lo = mid + 1;
      else hi = mid;
    }
    const i = lo;
    const tSlice = this.t.slice(i);
    for (const c of this.charts) {
      const data = [tSlice, ...c.def.series.map((s) => this.cols.get(s.key)!.slice(i))] as uPlot.AlignedData;
      c.u.batch(() => {
        c.u.setData(data, true);
        c.u.setScale('x', { min: tMin, max: tMax });
      });
      this.updateLegend(c);
    }
  }

  /** Valores de la leyenda: los del cursor si está sobre el gráfico, si no el último. */
  private updateLegend(c: { def: PlotDef; u: uPlot; values: HTMLElement[] }) {
    const idx = c.u.cursor.idx;
    const n = c.u.data[0]?.length ?? 0;
    c.def.series.forEach((s, k) => {
      const col = c.u.data[k + 1] as (number | null)[] | undefined;
      const v = col ? col[idx ?? n - 1] : null;
      c.values[k].textContent = v == null ? '—' : v.toFixed(s.decimals);
    });
  }

  private size() {
    const w = Math.max(240, this.root.clientWidth - 8);
    if (fitsHeight() && this.root.clientHeight > 0) {
      // Reparte el alto del contenedor entre los cuatro gráficos (cabecera ~30 px cada uno)
      const h = Math.floor((this.root.clientHeight - 12) / this.plots.length) - 30;
      return { width: w, height: Math.max(80, Math.min(240, h)) };
    }
    return { width: w, height: w < 600 ? 120 : 150 };
  }

  private resize() {
    const s = this.size();
    for (const { u } of this.charts) u.setSize(s);
  }

  private build() {
    for (const { u } of this.charts) {
      u.series.forEach((s, k) => {
        if (k > 0) this.visibility.set((s as uPlot.Series & { key: string }).key, s.show !== false);
      });
      u.destroy();
    }
    this.charts = [];
    this.root.innerHTML = '';

    const ink3 = cssVar('--ink-3');
    const grid = cssVar('--line-soft');
    const tick = cssVar('--line');
    const markerColor = cssVar('--marker');
    const font = '11px "JetBrains Mono", Menlo, monospace';
    const yFont = '9.5px "JetBrains Mono", Menlo, monospace';

    const zoomAll = (from: uPlot) => {
      if (from.select.width < 4 || !this.paused) {
        from.setSelect({ left: 0, top: 0, width: 0, height: 0 }, false);
        return;
      }
      const min = from.posToVal(from.select.left, 'x');
      const max = from.posToVal(from.select.left + from.select.width, 'x');
      if (this.replay) this.zoom = { min, max };
      for (const { u } of this.charts) {
        u.setScale('x', { min, max });
        u.setSelect({ left: 0, top: 0, width: 0, height: 0 }, false);
      }
    };
    const playColor = cssVar('--ink-2');

    this.plots.forEach((def, idx) => {
      const host = document.createElement('div');
      host.className = 'plot';
      const head = document.createElement('div');
      head.className = 'plot-head';
      head.innerHTML = `<div class="plot-title">${def.title}${def.unit ? `<span class="u">[${def.unit}]</span>` : ''}</div>`;
      const legend = document.createElement('div');
      legend.className = 'legend';
      const values: HTMLElement[] = [];
      const toggles: HTMLButtonElement[] = [];
      def.series.forEach((s) => {
        const b = document.createElement('button');
        b.type = 'button';
        b.className = 'lg';
        b.title = 'Mostrar u ocultar';
        b.setAttribute('aria-pressed', String(this.visibility.get(s.key)));
        const dash = s.dash ? `stroke-dasharray="${s.dash.map((d) => d * 0.8).join(' ')}"` : '';
        b.innerHTML =
          `<svg width="20" height="6" aria-hidden="true"><line x1="1" y1="3" x2="19" y2="3" stroke="${cssVar(`--series-${s.slot}`)}" stroke-width="2.5" ${dash}/></svg>` +
          `<span class="lbl">${s.label}</span><span class="v mono">—</span>`;
        values.push(b.querySelector('.v')!);
        toggles.push(b);
        legend.append(b);
      });
      head.append(legend);
      // La leyenda va en una sola fila; si no cabe se desplaza en horizontal (también con la rueda)
      legend.addEventListener(
        'wheel',
        (e) => {
          if (legend.scrollWidth <= legend.clientWidth || Math.abs(e.deltaX) > Math.abs(e.deltaY)) return;
          legend.scrollLeft += e.deltaY;
          e.preventDefault();
        },
        { passive: false },
      );
      host.append(head);
      this.root.append(host);

      const opts: uPlot.Options = {
        ...this.size(),
        cursor: {
          sync: { key: this.syncKey },
          drag: { x: true, y: false, setScale: false },
        },
        scales: { x: { time: false, auto: false } },
        legend: { show: false },
        series: [
          { label: 't', value: (_u, v) => (v == null ? '—' : `${v.toFixed(2)} s`) },
          ...def.series.map((s) => ({
            key: s.key,
            label: s.label,
            stroke: cssVar(`--series-${s.slot}`),
            width: 2,
            dash: s.dash,
            show: this.visibility.get(s.key),
            spanGaps: false,
            points: { show: false },
            value: (_u: uPlot, v: number | null) => (v == null ? '—' : v.toFixed(s.decimals)),
          })),
        ],
        axes: [
          {
            stroke: ink3, font, size: idx === this.plots.length - 1 ? 32 : 22,
            grid: { stroke: grid, width: 1 }, ticks: { stroke: tick, width: 1, size: 4 },
            values: idx === this.plots.length - 1 ? undefined : () => [],
          },
          // Eje y: letra pequeña y marcas cada ≥ 18 px, para leer el rango aun en gráficos bajos
          { stroke: ink3, font: yFont, size: 44, space: 18, gap: 3, grid: { stroke: grid, width: 1 }, ticks: { stroke: tick, width: 1, size: 3 } },
        ],
        hooks: {
          setSelect: [zoomAll],
          setCursor: [
            (u) => {
              this.updateLegend({ def, u, values });
              if (this.onCursor && idx === 0) {
                const i = u.cursor.idx;
                this.onCursor(i == null ? null : ((u.data[0][i] as number) ?? null));
              }
            },
          ],
          draw: [
            (u) => {
              const { ctx, bbox } = u;
              const xMin = u.scales.x.min!;
              const xMax = u.scales.x.max!;
              ctx.save();
              ctx.strokeStyle = markerColor;
              ctx.fillStyle = markerColor;
              ctx.lineWidth = devicePixelRatio;
              ctx.setLineDash([3 * devicePixelRatio, 3 * devicePixelRatio]);
              ctx.font = `${10 * devicePixelRatio}px "JetBrains Mono", Menlo, monospace`;
              // Etiquetas en hasta 3 renglones para que no se encimen; si no caben, sólo la línea
              const rowEnd = [-Infinity, -Infinity, -Infinity];
              for (const m of this.markers) {
                if (m.t < xMin || m.t > xMax) continue;
                const x = Math.round(u.valToPos(m.t, 'x', true));
                ctx.beginPath();
                ctx.moveTo(x, bbox.top);
                ctx.lineTo(x, bbox.top + bbox.height);
                ctx.stroke();
                if (idx !== 0) continue;
                const w = ctx.measureText(m.label).width;
                const row = rowEnd.findIndex((end) => x > end + 6 * devicePixelRatio);
                if (row < 0) continue;
                ctx.fillText(m.label, x + 4 * devicePixelRatio, bbox.top + (11 + row * 12) * devicePixelRatio);
                rowEnd[row] = x + 4 * devicePixelRatio + w;
              }
              if (this.playhead !== null && this.playhead >= xMin && this.playhead <= xMax) {
                const x = Math.round(u.valToPos(this.playhead, 'x', true));
                ctx.setLineDash([]);
                ctx.strokeStyle = playColor;
                ctx.lineWidth = 1.5 * devicePixelRatio;
                ctx.beginPath();
                ctx.moveTo(x, bbox.top);
                ctx.lineTo(x, bbox.top + bbox.height);
                ctx.stroke();
              }
              ctx.restore();
            },
          ],
        },
      };
      const u = new uPlot(opts, [[], ...def.series.map(() => [])] as uPlot.AlignedData, host);
      u.over.addEventListener('dblclick', () =>
        setTimeout(() => {
          this.zoom = null;
          this.render();
        }, 0),
      );
      toggles.forEach((b, k) =>
        b.addEventListener('click', () => {
          const show = b.getAttribute('aria-pressed') !== 'true';
          u.setSeries(k + 1, { show });
          b.setAttribute('aria-pressed', String(show));
          this.visibility.set(def.series[k].key, show);
        }),
      );
      this.charts.push({ def, u, host, values });
    });
    this.render();
  }
}
