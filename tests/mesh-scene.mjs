// Scenes that use every style field, made without any game. They go through
// TAF-Retro's real encoder with a tiny budget, so artwork is retired too.
// RELAY_SCENE_ROOT points at a checkout holding experiments/n64-scene.
import { writeFileSync, mkdirSync } from 'node:fs';
import { resolve } from 'node:path';
import { pathToFileURL } from 'node:url';
import { setup, frame } from '../rbi/transport.mjs';
const from = pathToFileURL(resolve(process.env.RELAY_SCENE_ROOT || '../TAF-Retro', 'experiments/n64-scene') + '/').href;
const { Encoder } = await import(from + 'encoder.mjs'), { Scene } = await import(from + 'scene.js');
export const packets = [];
let seed=7; const rnd=()=>(seed=(Math.imul(seed,1103515245)+12345)>>>0)/2**32, ri=(a,b)=>a+Math.floor(rnd()*(b-a+1)), pick=a=>a[ri(0,a.length-1)];
const tex=Array.from({length:12},(_,id)=>{const w=pick([4,8,16,32,13]),h=pick([4,8,16,32,11]),px=new Uint8Array(w*h*4),n=id%3?6:400,pal=Array.from({length:n},()=>[ri(0,255),ri(0,255),ri(0,255),pick([0,90,255])]);for(let i=0;i<w*h;i++)px.set(pick(pal),i*4);return{id,w,h,wx:pick(['edge','repeat','mirror']),wy:pick(['edge','repeat','mirror']),px};});
const mesh=Array.from({length:10},(_,id)=>{const n=ri(4,30),v=new Int32Array(n*7);for(let i=0;i<n;i++)v.set([ri(-400,400),ri(-400,400),ri(-400,400),ri(-4000,4000),ri(-4000,4000),(ri(0,255)<<24)|(ri(0,255)<<16)|(ri(0,255)<<8)|ri(0,255),id%2?ri(0,1):0],i*7);return{id,v,n,tris:Array.from({length:ri(4,20)*3},()=>ri(0,n-1))};});
const A=['last','tex0','tex1','flat','shade','env','one'],B=['last','tex0','tex1','flat','shade','env','zero'],C=['tex0','tex1','flat','shade','env','zero','tex0.a','tex1.a','flat.a','shade.a','env.a','lod','mixf'],D=['last','tex0','tex1','flat','shade','env','one','zero'],AC=['tex0','tex1','flat','shade','env','zero'];
const styles=Array.from({length:40},()=>{const st=()=>[pick(A),pick(B),pick(C),pick(D),pick(AC),pick(AC),pick([...AC,'lod','mixf']),pick([...AC,'one'])],lit=rnd()<.4,how=pick(['solid','solid','mix','add']);return{stages:rnd()<.5?[st()]:[st(),st()],fog:pick([null,null,'shade','fixed']),how,cut:pick([null,null,null,'half','trace','level']),level:ri(0,255),test:rnd()<.8,write:rnd()<.7,flatz:rnd()<.1?rnd():null,zmode:pick([0,0,2,3]),cull:pick([0,1,2,0]),smooth:rnd()<.7,flat:rnd()<.2,lit,sphere:pick([0,0,0,1,2]),fogz:false,shade:true,persp:true};});
const P=[1.3,0,0,0,0,1.7,0,0,0,0,-1.01,-1,0,0,-20,0],view=[160,120,160,120,.5,.5],c=()=>((ri(0,2**24-1)<<8)|ri(0,255))>>>0;
const E = new Encoder({ budget: { textures: 6, meshes: 5, styles: 14, eyes: 1, texels: 1500, corners: 120 } }), S = new Scene(), out = [], wire = [];
const objs=Array.from({length:60},()=>{const s=pick(styles),fogz=rnd()<.3?[ri(-3000,3000),ri(-200,300)]:null,rect=rnd()<.25,t=[pick(tex),pick(tex)];return{s:{...s,fogz:!!fogz,tex:[t[0].id,t[1].id]},art:t,prim:c(),env:c(),primf:rnd(),fog:c(),blend:0,scissor:rnd()<.2?[40,30,250.5,200]:[0,0,320,240],place:[0,1].map(()=>[pick([1,.5,2]),pick([1,.5,2]),ri(-64,64)/4,ri(-64,64)/4]),...(rect?{rect:[ri(-20,200),ri(-20,150),ri(200,340),ri(150,260)],uv:[ri(-500,500)/32,ri(-500,500)/32,ri(-2000,2000)/1024,0,0,ri(-2000,2000)/1024]}:{mesh:pick(mesh),P,view,scale:[1/64,1/64],fogz,lights:s.lit||s.sphere?{ambient:ri(0,0x404040),list:[{d:[ri(-100,100),ri(-100,100),100],rgb:ri(0,0xffffff)}],look:[[1,0,0],[0,1,0]]}:null,at:[ri(-900,900),ri(-700,700),ri(-3500,300)],sp:rnd()})};});
for(let f=0;f<120;f++){const list=[{clear:'depth'},{s:{...styles[0],stages:[['zero','zero','zero','flat','zero','zero','zero','one']],fog:null,how:'solid',cut:null,test:false,write:false,flatz:null,zmode:0,cull:0,tex:[null,null],fogz:false},art:[null,null],prim:0x203050ff,env:0,primf:0,fog:0,blend:0,scissor:[0,0,320,240],place:[null,null],rect:[0,0,320,240],uv:null}];
 for(let i=0;i<400&&f%3===0;i+=4)list.push({...list[1],prim:c(),rect:[ri(0,318),ri(0,238),0,0].map((v,k,a)=>k<2?v:a[k-2]+1),uv:null});
 const start=(f>>3)*3%40;for(const o of objs.slice(start,start+20)){if(!o.mesh){list.push(o);continue;}const a=f*.05*(o.sp+.2),q=[Math.cos(a),0,Math.sin(a),0,0,1,0,0,-Math.sin(a),0,Math.cos(a),0,...o.at,1],g=q.slice();g[13]+=100;list.push({...o,mats:[q,g]});}
 const scene={draws:list,gamma:f%7===0}; globalThis.onScene?.(scene); const p=E.frame(scene); packets.push(Buffer.from(p)); S.next(p,{texture(){},mesh(){}});
 const state=Buffer.concat(S.nodes.map(m=>m?Buffer.concat([Buffer.of(1),Buffer.from(Float32Array.from(m).buffer)]):Buffer.of(0)));
 const head=Buffer.alloc(12);head.writeUInt32LE(p.length);head.writeUInt32LE(S.nodes.length,4);head.writeUInt32LE(S.draws.length,8);out.push(head,p,state);
 if(f<4)wire.push(frame(p,7,f+1));}
mkdirSync('build',{recursive:true});writeFileSync('build/mesh-scene.bin',Buffer.concat(out));
writeFileSync('build/mesh-scene.txt',[setup({scene:1,size:[320,240]},[],7),...wire,setup({scene:2,size:[320,240]},[],7),setup({scene:1,size:[640,240]},[],7),frame(Buffer.of(1,2,3,4),7,2),setup({scene:1,size:[640,480]},[],7)].join('\n')+'\n');
