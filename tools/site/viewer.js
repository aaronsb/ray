import { PerspectiveCamera, Scene, WebGLRenderer } from "three";
import { OrbitControls } from "three/addons/controls/OrbitControls.js";
import { SparkRenderer, SplatMesh } from "@sparkjsdev/spark";

export async function start(panel, status) {
  const stage = panel.querySelector("#stage");
  const renderer = new WebGLRenderer();
  const canvas = renderer.domElement;
  canvas.setAttribute("aria-label", "Gaussian capture of Ray’s basic scene");
  renderer.setPixelRatio(Math.min(devicePixelRatio, 1.5));
  const scene = new Scene();
  const camera = new PerspectiveCamera(44, 1, 0.02, 20000);
  const controls = new OrbitControls(camera, canvas);
  controls.minDistance = 2;
  controls.maxDistance = 40;
  controls.maxPolarAngle = Math.PI / 2;

  // Sort completion can arrive after the camera stops. Redraw on demand.
  let pending = false;
  function redraw() {
    if (pending) return;
    pending = true;
    requestAnimationFrame(() => {
      pending = false;
      renderer.render(scene, camera);
    });
  }
  const spark = new SparkRenderer({ renderer, onDirty: redraw });
  scene.add(spark);
  const capture = new SplatMesh({
    url: new URL("./basic.spz", import.meta.url).href,
    raycastable: false,
    onProgress({ loaded, total }) {
      status(total && loaded < total ? `Loading ${Math.round(100 * loaded / total)}%` : "Preparing splats…");
    }
  });
  await capture.initialized;
  capture.scale.setScalar(5);
  scene.add(capture);

  const views = {
    start: [4.66818, 9.62966, 15.09096, 1],
    back: [-4.66818, 9.62966, -15.09096, 1],
    sky: [4.66818, 3.5, 15.09096, 3.2],
  };
  const buttons = panel.querySelectorAll("[data-view]");
  function select(name) {
    const [x, y, z, height] = views[name];
    camera.position.set(x, y, z);
    controls.target.set(0, height, 0);
    controls.update();
    for (const button of buttons) button.setAttribute("aria-pressed", button.dataset.view === name);
    redraw();
  }
  for (const button of buttons) button.onclick = () => select(button.dataset.view);
  controls.addEventListener("change", redraw);
  controls.addEventListener("start", () => {
    for (const button of buttons) button.setAttribute("aria-pressed", false);
  });
  const full = panel.querySelector("#fullscreen");
  full.hidden = !document.fullscreenEnabled;
  full.onclick = () => document.fullscreenElement ? document.exitFullscreen() : panel.requestFullscreen();
  document.addEventListener("fullscreenchange", () => {
    full.textContent = document.fullscreenElement ? "Exit full screen" : "Full screen";
  });
  panel.querySelector("#toolbar").hidden = false;
  function resize() {
    const { clientWidth: width, clientHeight: height } = stage;
    if (!width || !height) return;
    renderer.setSize(width, height, false);
    camera.aspect = width / height;
    camera.fov = 2 * Math.atan(Math.max(.30, (4 / 3) * .4 / camera.aspect)) * 180 / Math.PI;
    camera.updateProjectionMatrix();
    redraw();
  }
  stage.append(canvas);
  stage.querySelector("img").hidden = true;
  canvas.addEventListener("webglcontextlost", () => status("Graphics context lost. Reload to try again."));
  new ResizeObserver(resize).observe(stage);
  select("start");
  resize();
  status("");
}
