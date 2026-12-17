const examples = [...document.querySelectorAll("#examples a")];
const diamond = document.querySelector("#diamond");
const motion = document.querySelector("#motion");
const still = diamond.src;
let playing = !matchMedia("(prefers-reduced-motion: reduce)").matches && !navigator.connection?.saveData;

function updateSwing() {
  const active = playing && !document.querySelector("#pendant").hidden;
  const src = active ? new URL("media/pendant.gif", document.baseURI).href : still;
  if (src !== diamond.src) diamond.src = src;
  motion.textContent = active ? "Stop swing" : "Play swing";
}
motion.hidden = false;
motion.onclick = () => {
  playing = !playing;
  updateSwing();
};

function showExample() {
  const current = examples.find(link => link.hash === location.hash) || examples[0];
  for (const link of examples) {
    const selected = link === current;
    document.querySelector(link.hash).hidden = !selected;
    if (selected) link.setAttribute("aria-current", "true");
    else link.removeAttribute("aria-current");
  }
  updateSwing();
}
for (const link of examples) {
  link.addEventListener("click", event => {
    if (event.ctrlKey || event.metaKey || event.shiftKey || event.altKey) return;
    event.preventDefault();
    if (location.hash !== link.hash) history.pushState(null, "", link.hash);
    showExample();
  });
}
window.addEventListener("hashchange", showExample);
showExample();

const box = document.querySelector("#box");
const swap = document.querySelector("#swap");
const redLeft = box.src;
const greenLeft = new URL("media/radiosity-reversed.png", document.baseURI).href;
swap.hidden = false;
swap.onclick = () => {
  const reverse = box.src === redLeft;
  box.src = reverse ? greenLeft : redLeft;
  box.alt = `White blocks with a ${reverse ? "green" : "red"} wall on the left and a ${reverse ? "red" : "green"} wall on the right`;
};

const divider = document.querySelector(".compare input");
function split() {
  const comparison = divider.parentElement;
  comparison.style.setProperty("--split", divider.value + "%");
  comparison.querySelector(".off").hidden = divider.valueAsNumber < 20;
  comparison.querySelector(".on").hidden = divider.valueAsNumber > 80;
  divider.setAttribute("aria-valuetext", divider.value + "% of the view with dispersion off");
}
divider.addEventListener("input", split);
split();

const panel = document.querySelector("#sweep");
const button = panel.querySelector("#load");
const output = panel.querySelector("output");
function status(text) {
  output.hidden = !text;
  output.textContent = text;
}
button.addEventListener("click", async () => {
  button.hidden = true;
  status("Opening viewer…");
  try {
    const { start } = await import("./viewer.js");
    await start(panel, status);
  } catch (error) {
    console.error(error);
    status("Unable to open the 3D view. Check WebGL 2 and reload, or use the rear view.");
  }
});
