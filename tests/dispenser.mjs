// Run the packaged simulation with real Rapier and a recording WebGL stub.
import assert from 'node:assert/strict';
import {readFile} from 'node:fs/promises';
import {pathToFileURL} from 'node:url';

let centers, frame, passes=0, time=0;
const rows=new Float32Array(48*256);
const gl=new Proxy({
  POINTS:1, NO_ERROR:0, FRAMEBUFFER_COMPLETE:true,
  getUniformLocation:(prog,name)=>name,
  uniform4fv(loc,data){if(loc==="bodies[0]") centers=data.slice();},
  getError:()=>0,
  texSubImage2D(target,level,x,y,width,height,format,type,data){
    rows.set(data,256*y);
  },
  drawArrays(mode){if(mode===this.POINTS) passes++;}
},{get:(obj,key)=>obj[key]??(()=>true)});
const nodes={};
const control=id=>nodes[id]??={value:0,selectedIndex:0,add(){},getContext:()=>gl};
globalThis.document={querySelector:control,querySelectorAll:()=>[]};
globalThis.Option=class {};
globalThis.requestAnimationFrame=callback=>{frame=callback;};
globalThis.fetch=async path=>{
  if(path==='scene.json') return {ok:true,json:async()=>JSON.parse(await readFile(process.argv[2]))};
  const data=await readFile(path);
  return {ok:true,json:()=>JSON.parse(data),arrayBuffer:()=>Uint8Array.from(data).buffer};
};
function advance(frames){
  for(let i=0;i<frames;i++) frame(time+=50);
}
function empty(){
  advance(100);
  assert.equal(control('#stats').textContent,'0 / 48');
}

if(process.argv[2]) globalThis.location={protocol:'ray:'};
await import(pathToFileURL(process.cwd()+'/demo.js'));
if(process.argv[2]){
  const key=key=>document.onkeydown({key,target:{matches:()=>false},preventDefault(){}});
  if(process.argv[3].endsWith('gumballs.scene')){
    advance(1);
    assert.equal(control('#stats').textContent,'1 / 48');
    advance(110);
    assert.equal(control('#stats').textContent,'8 / 48');
    key('c');
    empty();
    key(' ');
    advance(1);
    assert.equal(control('#stats').textContent,'1 / 48');
    assert.equal(rayCommand(['call','missing']),false);
    rayCommand(['clear']);
    assert.equal(rayCommand(['spawn','lens']),true);
    assert.equal(rayCommand(['move',0,.7,1,0]),true);
    advance(1);
    assert.ok(Math.abs(centers[0]-.7)<.01);
  }else{
    advance(5);
    assert.equal(control('#stats').textContent,'0 / 48');
    advance(8);
    assert.equal(control('#stats').textContent,'2 / 48');
    assert.ok(centers[0]<0 && centers[4]>0);
    rayCommand(['clear']);
    empty();
  }
  process.exit(0);
}
empty();
control('#shape').value='Sphere';
control('#material').selectedIndex=4;
control('#mix').value=75;
control('#enabled').checked=true;
for(let i=0;i<5;i++) control('#drop').onclick();
control('#material').selectedIndex=3;
advance(80);
assert.deepEqual([0,1,2,3,4].map(i=>rows[256*i+252]),[0,1,2,3,0]);
control('#auto').onclick();
advance(20);
control('#drop').onclick();
control('#clear').onclick();
empty();

// Drop a second sphere slightly off center on the resting first sphere.
control('#drop').onclick();
advance(250);
const before=passes;
const start=centers[0];
assert.ok(before>0);
for(const id of ['material','mix','shape','chute','close']){
  document.oninput({target:{id}});
  advance(1);
}
assert.equal(passes,before);
document.oninput({target:{id:'lamp'}});
advance(1);
assert.equal(passes,before+1);
control('#chute').value=.18;
control('#drop').onclick();
advance(100);
assert.ok(passes>before+1);
assert.ok(Math.abs(centers[0]-start)>.05);
control('#reset').onclick();
empty();
