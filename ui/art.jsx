import {createElement as h} from 'taf/ui/node.js';
import {strWidth} from 'taf/term/width.js';

// The VGA image is a separate native layer. Its position comes from the same
// geometry as the picker, so it never obscures another action in a split tab.
export function art({m,w,H,inset,W,y,last,screen,put,line,action,footer,base,card,bar,hot,text,sub,gold,violet,dim,pad,align,fit}) {
  const compact=w<65, wide=m.artWide;
  const left=m.artLeft||W,files=m.artFiles||[],listY=m.artListY||6;
  const x=m.artX??inset, py=m.artY??9, cols=m.artW||W, ph=m.artH||0;
  const openW=compact?7:11,folderW=compact?9:13,sortW=compact?5:11;
  const findW=W-openW-folderW-sortW-3;
  const query=Array.from(String(m.query||''));
  while(query.length&&strWidth(query.join(''))>findW-4)query.shift();
  const label=m.searching?query.join('')+'▌':m.query||(compact?'Find':'Find by filename');
  line(inset,y,findW,' / '+label,m.searching?hot:sub,card,303);
  action(inset+findW+1,y,sortW,304,(compact?'':'S  ')+(m.artReverse?'Z-A':'A-Z'),false,violet);
  action(w-inset-folderW-openW-1,y,openW,300,compact?'O Open':'O  Open',false,sub);
  action(w-inset-folderW,y,folderW,301,compact?'F Folder':'F  Folder',true);

  const current=(m.artIndex||0)-(m.artFirst||0);
  const index=m.artTotal?(m.artIndex+1)+' / '+m.artTotal:'0 / 0';
  const title=m.artReady?m.artTitle:m.artName||'No matches';
  const panel=(xp,yp,n,height,bg)=>{if(height>0&&n>0)screen.fill(xp,yp,n,height,' ',{fg:text,bg})};
  line(inset,listY-1,left,pad(' '+(m.artSource||'Local art'),left-index.length-1)+index,sub,bar,307);
  if(files.length){
    put(inset,listY,left,<column>{files.map((filename,i)=>
      <text id={String(320+i)} w={left} h={1}
        fg={i===current?base:text} bg={i===current?hot:i%2?base:card}>
        {pad((i===current?'▸ ':'  ')+filename,left)}</text>)}</column>,files.length);
  }else{
    line(inset,listY,left,' No matches',sub,card);
  }
  const by=[m.artAuthor,m.artGroup].filter(Boolean).join('  /  ');
  const date=/^\d{8}$/.test(m.artDate||'') ? m.artDate.slice(0,4)+'-'+m.artDate.slice(4,6)+'-'+m.artDate.slice(6):m.artDate;
  const attrs=[m.artKind,m.artGrid,m.artIce?'iCE':''].filter(Boolean).join('   ');
  const palette=m.artPalette||[];
  function samples(ax,ay,n) {
    if(!palette.length)return;
    const dx=Math.floor(n/palette.length);
    put(ax,ay,n,<row>{palette.map(rgb=>
      <text w={dx} fg={rgb|0x1000000} bg={rgb|0x1000000}>{' '.repeat(dx)}</text>)}</row>);
  }
  if(wide&&m.artReady){
    const ty=last-8;
    const room=ty-(listY+files.length);
    if(room>=2)line(inset,ty-2,left,' R  Relay originals',dim,base,307);
    const start=Math.max(listY+files.length+1,ty);
    panel(inset,start,left,last-start,card);
    for(const [i,s,c] of [[0,m.artSauce?'SAUCE 00':'CP437',violet],
                         [1,m.artAuthor,text],[2,m.artGroup,sub],[3,date,sub],[4,m.artFont,dim]]){
      if(s&&start+i<last-1)line(inset+1,start+i,left-2,s,c,card);
    }
    if(start+5<last)samples(inset+1,last-1,left-2);
  }

  if(py-1<last){
    const status=wide?attrs:'';
    line(x,py-1,cols,pad(' '+title,Math.max(0,cols-status.length-1))+status,gold,bar,308);
  }
  if(ph>0){
    panel(x,py,cols,ph,card);
    if(!m.artReady){
      line(x,py+Math.floor(ph/2),cols,align(m.artName?'Cannot preview this file':'Try another search',cols),sub,card);
    }else if(m.artDetails){
      const fields=[by,[date,m.artFont].filter(Boolean).join('  /  '),attrs,'',...(m.artNotes||[])];
      for(let i=0;i<fields.length&&i+1<ph;i++)
        line(x+1,py+i+1,cols-2,' '+fields[i],i===0?hot:i<3?sub:text,card);
      if(ph>fields.length+3)samples(x+2,py+ph-2,Math.min(32,cols-4));
    }
  }
  if(!wide&&py-1<last-1&&m.artReady)
    line(inset,last-1,W,' '+by+(compact?'':'   '+attrs),sub,base);
  if(wide){
    const half=Math.floor((left-1)/2);
    action(inset,last,half,306,'‹  Prev',false,sub);
    action(inset+half+1,last,left-1-half,305,'Next  ›',false,sub);
    if(m.artReady){
      const iw=17;
      action(x,last,iw,308,m.artDetails?'I  Artwork':'I  Credits',false,violet);
      line(x+iw+1,last,cols-iw-20,fit(m.artName,cols-iw-20),dim);
      action(x+cols-18,last,18,302,'Enter  Play',true);
    }
  }else{
    const third=Math.floor((W-2)/3);
    action(inset,last,third,307,compact?'R Demo':'R Originals',false,sub);
    if(m.artReady){
      action(inset+third+1,last,third,308,m.artDetails?'I Art':'I Info',false,violet);
      action(inset+2*(third+1),last,W-2*(third+1),302,'Enter Play',true);
    }
  }
  footer(m.searching?'Type to filter   Enter  Done   Esc  Clear':
         compact?'↑ ↓  Browse   / Find   Enter Play':
         w<92?'↑ ↓  Browse   /  Find   O  Open   F  Folder   R  Originals':
         '↑ ↓  Browse    /  Search    O  Open    F  Folder    I  Credits    R  Originals    Esc  Back');
}
