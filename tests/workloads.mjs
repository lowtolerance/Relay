// Regenerate the reference TAF streams with RELAY_TAF_ROOT set to a TAF checkout.
import {writeFileSync,readFileSync,mkdirSync} from 'node:fs';
import {resolve} from 'node:path';
import {pathToFileURL} from 'node:url';
const file=p=>new URL('../'+p,import.meta.url);
const root=resolve(process.env.RELAY_TAF_ROOT||'../taf');
const mod=f=>import(pathToFileURL(resolve(root,'src/term/'+f+'.js')));
const {Screen,rgb}=await mod('screen'),{makeCaps}=await mod('caps'),{bitmapSurface,rasterFrame}=await mod('bitmap');
mkdirSync(file('assets'),{recursive:true});
const caps=makeCaps('modern',{kittyGraphics:true});
const surf=bitmapSurface(caps,'kitty');
let screen=new Screen(120,40);
for(let y=0;y<40;y++){
 for(let x=0;x<120;x++){
   const c='░▒▓▞▗▖▘▝▄▌▐█'[Math.floor(x/10)];
   const f=rgb(36+((x*37+y*75)%210),Math.round(255*x/120),Math.round(255*y/40));
   screen.set(x,y,c,f,rgb(10,16,26),0);
 }
}
screen.box(12,8,96,22,{fg:14,bg:0},{kind:'double',title:'TAF NATIVE'});
for(let y=10;y<28;y++)screen.put(15,y,'  '+String(y).padStart(2,'0')+'    Nightline   /   ANSI     ██▀  ░▒▓   ║   Full-color text   ┌──┬──┐    120 × 40',{fg:rgb(244,129+y*4,171),bg:0});
screen.put(0,39,'RELAY',{fg:15,bg:1});
writeFileSync(file('assets/grid.taf'),Buffer.from(screen.render(caps)));
const raster=rasterFrame({width:320,height:200,sample(x,y){return ((x^y)&255)<<16|(y*7&255)<<8|(x*3&255)}});
writeFileSync(file('assets/bitmap.taf'),Buffer.from('\x1b[H'+surf.draw(raster,120,40)));
const coast=readFileSync(file('assets/coast.rgb'));
if(coast.length!==480*156*3)throw Error('Incorrect RGB pattern length');
const photo=rasterFrame({width:480,height:156,sample:(x,y)=>coast.readUIntBE(3*(x+y*480),3)});
writeFileSync(file('assets/coast.taf'),Buffer.from('\x1b[H'+surf.draw(photo,80,13)));

