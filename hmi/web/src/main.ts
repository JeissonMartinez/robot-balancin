/**
 * Punto de entrada de la HMI: conecta los módulos de la interfaz con el gateway.
 * Arquitectura y fases en docs/hmi/PLAN.md.
 */
import './styles/tokens.css';
import './styles/base.css';
import './styles/layout.css';

import { Gateway, api } from './core/gateway';
import { Traces } from './plots/traces';
import { PoseIntegrator } from './scene/pose';
import { RobotScene } from './scene/scene';
import { setupHistory } from './ui/history';
import { setupMotors } from './ui/motors';
import { setupDrive } from './ui/drive';
import { setupConnection } from './ui/connection';
import { setupCommands } from './ui/commands';
import { describeEvent, setupLog } from './ui/log';
import { setupParams } from './ui/params';
import { setupParamSets } from './ui/paramsets';
import { setupTheme } from './ui/theme';
import { setupTiles } from './ui/tiles';
import { setupWifi } from './ui/wifi';
import { ensureAccess } from './ui/login';

const $ = <T extends HTMLElement = HTMLElement>(id: string) => document.getElementById(id) as T;

/** Debe coincidir con __version__ del gateway (hmi/gateway/app/__init__.py). */
const HMI_VERSION = '0.12.0';

const gw = new Gateway();

setupTheme($<HTMLButtonElement>('btnTema'));
setupConnection($('conexion'), $('conHint'), gw);
setupTiles($('tiles'), gw);
const log = setupLog($('log'), $<HTMLButtonElement>('btnLogLimpiar'), gw);
const note = (m: string, bad = false) => log.add('hmi', m, bad ? 'bad' : '');
setupParams($('parametros'), $('parHead'), gw, note);
setupParamSets($('juegos'), gw, note);
setupCommands($('comandos'), gw, note);
setupWifi($('wifi'), gw, note);
setupDrive($('conducir'), gw, note);

// ------------------------------------------------------------ en vivo: escena y trazas
const traces = new Traces($('plots'));
const integrator = new PoseIntegrator();
const scene = new RobotScene($('escenaVivo'), {
  onRecenter: () => {
    integrator.recenter();
    scene.setPose(integrator.pose);
  },
});
gw.on('frames', (fs) => {
  traces.push(fs);
  for (const f of fs) integrator.push(f);
  scene.setPose(integrator.pose);
});

let session: number | null = null;
gw.on('status', (s) => {
  if (s.session_id !== session) {
    session = s.session_id;
    if (session !== null) {
      traces.reset();
      integrator.reset();
      scene.setPose(null);
    }
  }
});

// ------------------------------------------------------------ pestañas: en vivo / historial / motores
const history = setupHistory($('panelHistorial'), gw, (m, bad = false) => log.add('hmi', m, bad ? 'bad' : ''));
const motors = setupMotors($('panelMotores'), gw, note);
const tabBtns = [...document.querySelectorAll<HTMLButtonElement>('#cardVista .tabs button')];
function setTab(t: string) {
  tabBtns.forEach((b) => b.setAttribute('aria-pressed', String(b.dataset.tab === t)));
  $('panelVivo').hidden = t !== 'vivo';
  $('panelHistorial').hidden = t !== 'historial';
  $('panelMotores').hidden = t !== 'motores';
  $('vivoCtl').hidden = t !== 'vivo';
  history.setActive(t === 'historial');
  if (t === 'motores') motors.shown();
  try {
    localStorage.setItem('vista', t);
  } catch {
    /* sin almacenamiento */
  }
}
tabBtns.forEach((b) => b.addEventListener('click', () => setTab(b.dataset.tab!)));

// ------------------------------------------------------------ panel de control: una pestaña a la vez
// PC y tablet: cada tarjeta del panel lateral pertenece a una pestaña (data-side) y sólo se
// muestran las de la pestaña elegida. En el celular mandan las pestañas de abajo (layout.css).
const SIDE_TABS = ['manejo', 'parametros', 'conexion', 'registro'];
const sideBtns = [...document.querySelectorAll<HTMLButtonElement>('#sideTabs button')];
const sideItems = [...document.querySelectorAll<HTMLElement>('.side-scroll > [data-side]')];
const logBadge = $('logBadge');
let sideTab = 'manejo';
let unreadBad = 0;
const narrow = matchMedia('(max-width:700px)');
/** En el celular no se oculta nada aquí: qué tarjetas se ven lo decide la barra inferior. */
function applySide() {
  sideItems.forEach((el) => (el.hidden = !narrow.matches && el.dataset.side !== sideTab));
}
narrow.addEventListener('change', applySide);
function setSideTab(t: string) {
  sideTab = SIDE_TABS.includes(t) ? t : 'manejo';
  sideBtns.forEach((b) => b.setAttribute('aria-pressed', String(b.dataset.side === sideTab)));
  applySide();
  if (sideTab === 'registro') {
    unreadBad = 0;
    logBadge.hidden = true;
    const l = $('log');
    l.scrollTop = l.scrollHeight;
  }
  try {
    localStorage.setItem('panel', sideTab);
  } catch {
    /* sin almacenamiento */
  }
}
sideBtns.forEach((b) => b.addEventListener('click', () => setSideTab(b.dataset.side!)));
/** Un error que llega con el registro oculto se cuenta en su pestaña. */
function noteBad() {
  if (sideTab === 'registro') return;
  unreadBad++;
  logBadge.textContent = unreadBad > 9 ? '9+' : String(unreadBad);
  logBadge.hidden = false;
}

// ------------------------------------------------------------ celular: pestañas abajo
// En pantallas angostas cada pestaña muestra sólo sus tarjetas (ver layout.css). "En vivo" e
// "Historial" usan la misma tarjeta de la vista, así que también cambian su pestaña interna.
const phone = matchMedia('(max-width:700px)');
const mnavBtns = [...document.querySelectorAll<HTMLButtonElement>('#mnav button')];
function setMobileTab(m: string) {
  document.body.dataset.m = m;
  mnavBtns.forEach((b) => (b.dataset.m === m ? b.setAttribute('aria-current', 'page') : b.removeAttribute('aria-current')));
  if (m === 'vivo') setTab('vivo');
  if (m === 'hist') setTab('historial');
  if (m === 'mot') setTab('motores');
  window.scrollTo({ top: 0 });
}
mnavBtns.forEach((b) => b.addEventListener('click', () => setMobileTab(b.dataset.m!)));
function applyPhone() {
  if (phone.matches) setMobileTab(gw.status?.state === 'connected' ? 'vivo' : 'con');
  else delete document.body.dataset.m;
}
phone.addEventListener('change', applyPhone);
applyPhone();
// Al conectarse, del panel de conexión se pasa a ver el robot
let wasConnected = false;
gw.on('status', (s) => {
  const now = s.state === 'connected';
  if (phone.matches && now && !wasConnected && document.body.dataset.m === 'con') setMobileTab('vivo');
  wasConnected = now;
});
// Sin conexión, el panel abre en Conexión; conectado, en la última pestaña usada
setSideTab((() => {
  try {
    return localStorage.getItem('panel') ?? 'manejo';
  } catch {
    return 'manejo';
  }
})());
let sideAuto = false;
gw.on('status', (s) => {
  if (sideAuto || !gw.linkUp) return;
  sideAuto = true; // sólo con el primer estado que llega al abrir la página
  if (s.state !== 'connected') setSideTab('conexion');
});

setTab((() => {
  try {
    const v = localStorage.getItem('vista');
    return v === 'historial' || v === 'motores' ? v : 'vivo';
  } catch {
    return 'vivo';
  }
})());

// Fallas que detienen el robot (p. ej. un encoder que no cuenta): quedan a la vista junto a
// los botones de seguridad hasta que se arma de nuevo.
const falla = $('falla');
gw.on('event', (ev) => {
  const d = describeEvent(ev);
  if (d.cls === 'bad') noteBad();
  if (ev.kind === 'log' && typeof ev.payload?.msg === 'string' && ev.payload.msg.includes('FALLA')) {
    falla.textContent = ev.payload.msg.replace(/^>>\s*/, '');
    falla.hidden = false;
  }
  if (ev.kind === 'cmd' && ev.payload?.ok && ev.payload.cmd === 'arm') falla.hidden = true;
});
gw.on('status', (s) => {
  if (s.state !== 'connected') falla.hidden = true;
});

// Marca en las trazas los eventos que cambian el comportamiento del robot
gw.on('event', (ev) => {
  if (ev.t_ms === null) return;
  if (ev.kind === 'cmd' && ev.payload?.ok && ['set', 'defaults', 'estop', 'arm', 'calib', 'deadband'].includes(ev.payload.cmd)) {
    traces.addMarker(ev.t_ms, describeEvent(ev).text);
  }
});

const seg = $('segVentana');
for (const s of [5, 10, 30, 60]) {
  const b = document.createElement('button');
  b.type = 'button';
  b.textContent = `${s} s`;
  b.setAttribute('aria-pressed', String(s === traces.windowS));
  b.addEventListener('click', () => {
    traces.setWindow(s);
    seg.querySelectorAll('button').forEach((x) => x.setAttribute('aria-pressed', String(x === b)));
  });
  seg.append(b);
}

const btnPausa = $<HTMLButtonElement>('btnPausa');
const hint = $('trazasHint');
function setPaused(p: boolean) {
  traces.setPaused(p);
  btnPausa.setAttribute('aria-pressed', String(p));
  btnPausa.textContent = p ? 'Reanudar' : 'Pausar';
  hint.style.visibility = p ? 'visible' : 'hidden'; // reserva su lugar: la barra no salta
}
btnPausa.addEventListener('click', () => setPaused(btnPausa.getAttribute('aria-pressed') !== 'true'));
setPaused(false);

// ------------------------------------------------------------ seguridad
const btnEstop = $<HTMLButtonElement>('btnEstop');
const btnArm = $<HTMLButtonElement>('btnArm');

async function send(cmd: string) {
  const ack = await gw.command(cmd);
  if (!ack.ok) log.add('hmi', `${cmd}: ${ack.err}`, 'bad');
}
btnEstop.addEventListener('click', () => send('estop'));
btnArm.addEventListener('click', () => send('arm'));
document.addEventListener('keydown', (e) => {
  // Con un diálogo abierto, Esc sólo lo cierra
  if (e.key === 'Escape' && gw.status?.state === 'connected' && !document.querySelector('dialog[open]')) {
    e.preventDefault();
    send('estop');
  }
});

function renderSafety() {
  const on = gw.linkUp && gw.status?.state === 'connected';
  btnEstop.disabled = btnArm.disabled = !on;
  btnArm.classList.toggle('primary', on && gw.status?.robot_state === 'ESTOP');
}
gw.on('status', renderSafety);
gw.on('link', renderSafety);

// El gateway sirve la HMI desde el disco: tras actualizar el código, una página nueva puede
// quedar hablando con un gateway viejo que no conoce sus rutas. Se avisa en el registro.
gw.on('link', async (up) => {
  if (!up) return;
  try {
    const { version } = await api.info();
    if (version !== HMI_VERSION) {
      log.add('hmi', `El gateway es ${version ? `v${version}` : 'de una versión anterior'} y la HMI v${HMI_VERSION}: reiniciar el gateway (Ctrl+C y volver a arrancarlo).`, 'bad');
    }
  } catch {
    /* sin gateway */
  }
});

// Con clave configurada en el gateway, se pide antes de conectar
ensureAccess().then(({ required }) => {
  if (required) {
    const salir = document.createElement('button');
    salir.className = 'btn small';
    salir.textContent = 'Salir';
    salir.title = 'Olvidar la clave en este equipo';
    salir.addEventListener('click', async () => {
      await api.logout();
      location.reload();
    });
    document.querySelector('.pie')?.append(' · ', salir);
  }
  gw.start();
});
