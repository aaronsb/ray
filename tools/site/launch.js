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
    status("Unable to open the 3D view. Check WebGL 2 and reload, or use the stills below.");
  }
});
