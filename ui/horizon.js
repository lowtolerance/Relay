import {Screen,hex,lerpColor} from 'taf/term/screen.js';

// One TAF cell encodes a pair of pixels. The native compositor keeps this
// static layer across keyboard navigation, separately from the JSX frame.
globalThis.horizon = (width,height) => {
  const W=width*4,H=height*8, sky=new Screen(W,H/2);
  const ink=hex('090d20'),far=hex('562375'),lake=hex('28175d'),purple=hex('2d1761');
  const sunset=hex('fa5c8f'),violet=hex('9b49dd'),cyan=hex('70ffec'),gold=hex('ffcf73');
  const rnd=(x,y)=>((Math.imul(x,25943)^Math.imul(y,71423))&255)/256;
  const band=(t,a,b)=>lerpColor(a,b,Math.max(0,Math.min(1,t)));
  const cx=Math.floor(W*.751),cy=Math.floor(H*.45),r=Math.round(H*.338),shore=Math.floor(H*.72);
  function pixel(x,y){
    const v=y/H, dx=x-cx, dy=y-cy, rad=dx*dx+dy*dy;
    const glow=Math.max(0,1-Math.abs(dx)/(r*4));
    let color=band(v/.7,hex('171443'),hex('9240bf'));
    color=band(glow*glow*.84+v*.42,color,sunset);
    if(y<shore && rnd(x,y)>.985 && ((x*13+y*71)%5===0))color=band(rnd(x-3,y),violet,0x1ffffff);
    if(rad<r*r && (dy<1 || dy%4!==0))color=band((dy/r+.6)/1.4,hex('ffe990'),hex('ff657b'));
    if(y>=shore){
      let t=(y-shore)/(H-shore),wave=rnd(x>>2,y);
      color=band(t,lake,ink);
      if(wave<.36)color=band(glow*.64,color,violet);
      if(Math.abs(dx+(wave-.5)*30)<r*(1.1-t*.52) && wave>.35)
        color=band(t+.5*wave,sunset,purple);
    }else{
      for(let k=0;k<3;k++){
        let h=H*(.40-k*.11)*Math.min(1,Math.abs(dx)/(r*1.7));
        if(shore-y<h*(.66+.22*Math.sin(x/15+k*2)+.12*Math.sin(x/4.7)+rnd(x,13)*.08))
          color=[far,purple,ink][k];
      }
      if(x>W*.86||x<W*.636){
        const block=Math.floor(x/6),top=shore-Math.floor((.09+.2*rnd(block,18))*H);
        if(y>=top&&x%6<5)color=y>top&&y%3===1&&x%2===0&&rnd(x,y)>.49?
          (rnd(x-10,4)>.55?cyan:gold):ink;
      }
    }
    return x<W*.34?band(.92,color,ink):x<W*.54?band((.54-x/W)*4.6,color,ink):color;
  }
  for(let y=0;y<H;y+=2)for(let x=0;x<W;x++)
    sky.set(x,y/2,'▀',pixel(x,y),pixel(x,y+1),0);
  function dot(x,y,c){
    if(x<0||y<0||x>=W||y>=H)return;
    let i=(y>>1)*W+x;
    sky.set(x,y>>1,'▀',y&1?sky.fg[i]:c,y&1?c:sky.bg[i],0);
  }
  // Lattice broadcast mast, beacon and two transmission arcs.
  let tx=Math.floor(W*.566),ty=Math.floor(H*.205);
  for(let y=ty;y<shore;++y){
    let w=Math.floor((y-ty)*.16);
    for(let s of [-1,1]){
      dot(tx+s*w,y,ink);
      if((y-ty)%5===0)for(let i=-w;i<=w;i++)dot(tx+i,y,ink);
      dot(tx+s*Math.round(w*Math.abs((y-ty)%10-5)/5),y,ink);
    }
  }
  for(let i=-1;i<=1;i++)for(let j=-1;j<=1;j++)dot(tx+i,ty+j,0x1fff5ea);
  for(let a of [5,9])for(let d=-.76;d<.8;d+=.06)for(let s of [-1,1])
    dot(tx+s*Math.round(a*Math.cos(d)),ty+Math.round(a*Math.sin(d)),cyan);
  const font=['111110/110011/110011/111110/111100/110110/110011','111111/110000/110000/111110/110000/110000/111111',
    '110000/110000/110000/110000/110000/110000/111111','001100/011110/110011/110011/111111/110011/110011','110011/110011/011110/001100/001100/001100/001100'];
  const unit=Math.max(1,Math.min(Math.floor(W*.012),Math.floor(H/10)));
  for(let depth of [2,1,0]) font.forEach((letter,i)=>letter.split('/').forEach((bits,y)=>{
    for(let x=0;x<6;x++)if(bits[x]==='1')for(let u=0;u<unit;u++)for(let v=0;v<unit;v++){
      let c=depth===2?hex('131135'):depth===1?hex('5b4ac8'):band(y/6,hex('effffd'),cyan);
      dot(Math.floor(W*.052)+(i*7+x)*unit+u+Math.floor((6-y)*unit*.20)+depth,Math.floor((H-7*unit)/2)+y*unit+v+depth,c);
    }
  }));
  const out=new Uint32Array(W*H);
  for(let y=0;y<H;y++)for(let x=0;x<W;x++)out[y*W+x]=(0xff000000|(y&1?sky.bg:sky.fg)[(y>>1)*W+x])>>>0;
  return out.buffer;
};
