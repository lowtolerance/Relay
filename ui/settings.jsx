import {createElement as h} from 'taf/ui/node.js';
import {hex,lerpColor} from 'taf/term/screen.js';

// Retain TAF's explicit RGB tag all the way through paint(). One light option
// uses dark ink throughout, including the selection and its inverted label.
const schemes = [
  ['Nightfall','0b1021','141c34','202c4c','73f5db','f1f3ff','a6b6d3','ffbd72','c1abff','8395b8'],
  ['Orchid',   '1a0c25','2b1438','412051','ff94ce','fff2ff','ddbadf','ffd584','baadff','b193c4'],
  ['Ember',    '180e0c','2b1b18','412922','ffb058','fff4df','e2bfa5','ffdd77','ff9a89','c89f87'],
  ['Fern',     '071713','102922','193a30','aff485','e8ffe9','adcfb5','ffe282','85ebd9','92bca2'],
  ['Glacier',  '041522','0f2435','19364d','67dcff','eefbff','bad2e5','fff2a1','99c0ff','92afcb'],
  ['Paper',    'f9f3e7','eee9db','d9d3c6','006358','1a202d','444f5d','7a3c0d','503380','505969']
].map(([name,...colors])=>{
  const [base,card,bar,hot,text,sub,gold,violet,dim]=colors.map(hex);
  return {name,inks:{base,card,bar,hot,text,sub,gold,violet,dim}};
});
const accents=['Theme','Mint','Sky','Iris','Rose','Peach','Honey','Lime','Custom'];
const colors=['','66f1c2','6bd5ff','c5a7ff','ff91b5','ffa77e','ffdb64','bcf270'];
const modes=['Off','Fade','Wipe'];
const durations=[110,180,260,360];
function luminance(rgb){
  const channel=v=>{v=(v&255)/255;return v<=.04045?v/12.92:Math.pow((v+.055)/1.055,2.4)};
  return .2126*channel(rgb>>16)+.7152*channel(rgb>>8)+.0722*channel(rgb);
}
const code=c=>'#'+(c&0xffffff).toString(16).padStart(6,'0').toUpperCase();
function tint(value,inks){
  // The raised control surface has the least contrast with the theme ink.
  // Preserve the user's exact choice unless the selected text would vanish.
  const bg=luminance(inks.bar), light=luminance(inks.base)>0.5;
  let result=value;
  for(let n=0;n<32;n++){
    const v=luminance(result);
    if((light?(bg+.05)/(v+.05):(v+.05)/(bg+.05))>=4.5)break;
    result=lerpColor(value,inks.text,(n+1)/32);
  }
  return result;
}
export function palette(m){
  const inks=(schemes[m.theme]||schemes[0]).inks;
  const value=m.accent===8 && m.custom>=0 && m.custom<=0xffffff
    ? 0x1000000|m.custom : colors[m.accent]?hex(colors[m.accent]):inks.hot;
  return {...inks,hot:value===inks.hot?value:tint(value,inks)};
}

export function settings({m,w,H,inset,W,y,last,screen,put,line,action,footer,base,card,bar,
                          hot,text,sub,gold,violet,dim,pad,align}){
  const theme=m.theme||0, accent=m.accent||0, focus=m.setting||0;
  const mode=m.motion??1, speed=m.duration||180, skyline=!!(m.skyline??1);
  const title=schemes[theme]?.name||schemes[0].name;
  const state=m.modified?'Unsaved':m.applied?'Saved':'Current';
  const labelColor=m.modified?gold:m.applied?hot:sub;
  const span=last-y;
  function split(x,r,n,list,draw){
    list.forEach((v,i)=>{
      const left=Math.floor(i*(n+1)/list.length),right=Math.floor((i+1)*(n+1)/list.length);
      draw(x+left,r,right-left-1,v,i);
    });
  }
  function mini(x,r,n,id,s,active=false,clr=hot){
    put(x,r,n,<text id={String(id)} w={n} fg={active?base:clr}
             bg={active?clr:bar}>{align(s,n)}</text>);
  }
  if(typeof m.hexInput==='string'){
    const n=Math.min(58,W), x=Math.floor((w-n)/2), top=y+Math.max(0,Math.floor((span-13)/2));
    const complete=m.hexInput.length===6, sample=complete?0x1000000|parseInt(m.hexInput,16):bar;
    const adjusted=complete&&sample!==hot;
    line(x,top,n,'  CUSTOM ACCENT',hot,bar);
    line(x,top+1,n-8,'  #'+m.hexInput.padEnd(6,'_')+(complete?'   '+code(hot):'   RGB'),text,card);
    line(x+n-8,top+1,4,'',text,sample);
    line(x+n-4,top+1,4,'',text,hot);
    const count=span>=9?4:2;
    const start=top+(span>=9?3:2);
    for(let i=0;i<count;i++){
      const per=16/count;
      split(x,start+i*(span>=13?2:1),n,Array.from('0123456789ABCDEF').slice(i*per,(i+1)*per),
        (a,b,k,s,j)=>mini(a,b,k,570+i*per+j,s,false,i%2?hot:violet));
    }
    const bottom=Math.min(last,top+(span>=13?12:span>=9?9:5));
    if(span>=9)line(x,bottom-1,n,adjusted?'  Adjusted for readability':'  Enter six hexadecimal digits',adjusted?gold:sub);
    split(x,bottom,n,['Backspace','Use color','Cancel'],(a,b,k,s,i)=>
      mini(a,b,k,[562,560,561][i],s,i===1&&complete,i===1&&!complete?dim:hot));
    footer(w<56?'Enter  Use    Esc  Cancel':'Enter  Use color    Backspace  Erase digit    Esc  Cancel');
    return;
  }
  const names=['Theme','Accent','Transition','Duration','Skyline'];
  const values=[title,accents[accent]+'  '+code(hot),modes[mode],speed+' ms',skyline?'Show':'Hide'];
  const hints=['Choose a palette for local screens.','H  Enter a custom RGB color.',
               'Off removes page transitions.',mode?'Choose the transition time.':'Turn on a transition to use this.',
               'Hide to fit more boards on screen.'];
  const row=(r,n,i,compact=false)=>{
    const on=i===focus;
    const pref=(on?'▸ ':'  ')+names[i], val=values[i];
    const gap=compact?2:3;
    const lhs=Math.max(0,n-val.length-gap);
    const fg=on?text:sub,bg=on?bar:card;
    put(inset,r,n,<row id={String(500+i)} w={n} h={1}>
      <text w={lhs} fg={fg} bg={bg}>{pad(pref,lhs)}</text>
      <text w={n-lhs} fg={on?hot:sub} bg={bg}>{pad(val+' ›',n-lhs)}</text>
    </row>);
  };
  const links=(x,r,n)=>{
    split(x,r,n,['D  Directory','K  Board keys'],(a,b,k,s,i)=>mini(a,b,k,513+i,s,false,violet));
  };
  if(span>=6){
    line(inset,y,W-11,w>=64?'  WORKSPACE     /     Appearance':'  APPEARANCE',text,bar);
    line(inset+W-11,y,11,align(state,11),labelColor,bar);
  }
  if(W>=76 && span>=19){
    const left=Math.min(W-32,Math.floor(W*.61)), side=inset+left+2, right=W-left-2;
    const top=y+2, air=span>=25?1:0;
    row(top,left,0);
    split(inset,top+1,left,schemes,(x,r,n,t,i)=>{
      const c=t.inks;
      const a=Math.floor(n/3), b=n-2*a;
      put(x,r,n,<row id={String(520+i)} w={n}>
        <text w={a} bg={c.violet}>{' '.repeat(a)}</text>
        <text w={b} bg={c.hot}>{' '.repeat(b)}</text>
        <text w={a} bg={c.gold}>{' '.repeat(a)}</text>
      </row>);
      const name=n>=t.name.length?t.name:i===0?'Night':'Ice';
      mini(x,r+1,n,520+i,name,theme===i,theme===i?hot:sub);
    });
    const ar=top+4+air;
    row(ar,left,1);
    split(inset,ar+1,left,accents,(x,r,n,s,i)=>{
      const c=palette({...m,accent:i}).hot;
      const symbol=i===8?'#':i===0?'A':i===accent?'▸':' ';
      line(x,r,n,align(symbol,n),i===8&&accent!==8?hot:base,i===8&&accent!==8?bar:c,530+i);
    });
    const tr=ar+3+air;
    row(tr,left,2);
    split(inset,tr+1,left,modes,(x,r,n,s,i)=>mini(x,r,n,540+i,s,i===mode));
    const dr=tr+3+air;
    row(dr,left,3);
    split(inset,dr+1,left,durations,(x,r,n,s,i)=>mini(x,r,n,550+i,s+' ms',s===speed,s===speed?hot:sub));
    const sr=dr+3+air;
    row(sr,left,4);
    if(sr+2<last)line(inset,sr+2,left,'  '+hints[focus],sub);

    // The preview is local and fixed. No personal directory data is displayed.
    screen.fill(side,top,right,11,' ',{fg:text,bg:card});
    line(side,top,right,'  LIVE PREVIEW',violet,bar);
    const sx=side+2, sw=right-4;
    line(sx,top+2,sw,'Boards  /  Favorites',sub,card);
    line(sx,top+4,sw,pad('▸ Nightline',sw-7)+'SSH',base,hot);
    line(sx,top+5,sw,pad('  Northstar',sw-7)+'Telnet',text,base);
    line(sx,top+6,sw,pad('  Vertrauen',sw-7)+'Telnet',text,card);
    line(sx,top+8,sw,'3 boards',dim,card);
    line(sx,top+9,sw,'Enter  Connect',gold,card);
    line(side,top+12,right,'  BOARD SETTINGS',sub,base);
    links(side,top+13,right);
    if(span>=23){
      line(side,top+15,right,'  K edits the selected board.',sub);
      line(side,top+16,right,'  D opens all connections.',sub);
    }
    if(span>=27){
      line(inset,last-2,W,'  Your workspace palette leaves ANSI artwork and live board colors unchanged.',dim);
    }
  }else{
    const start=y+(span>=8?2:span>=6?1:0);
    const step=span>=15?2:1;
    for(let i=0;i<5;i++)row(start+i*step,W,i,true);
    const end=start+step*4;
    if(last-end>=3)line(inset,end+1,W,' '+hints[focus],sub);
    if(last-end>=4)links(inset,end+2,W);
    if(last-end>=6)mini(inset,end+4,W,538,'H  Custom accent',false,violet);
  }
  split(inset,last,Math.min(W,57),[m.applied?'Saved':'S  Save','R  Reset','Esc  Back'],
    (x,r,n,s,i)=>action(x,r,n,510+i,s,i===0,i===1?gold:hot));
  footer(w<52?'↑↓ Move  ←→ Edit  H Color':w<86?'↑↓  Move    ←→  Change    H  Color    S  Save':'↑ ↓  Move    ← →  Change    H  Custom color    S  Save    R  Reset    Esc  Back');
}
