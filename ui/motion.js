import {Screen,hex,lerpColor} from 'taf/term/screen.js';
import {composeTransition} from 'taf/ui/transition.js';
import {ease} from 'taf/ui/timeline.js';

// One TAF row is the horizontal mask for both text and native image layers.
// Reuse it across all rows. The terminal and mail contents never cross this API.
let before, after;
globalThis.transitionStep=(cols,kind,fraction)=>{
  const t=ease('easeInOutCubic',Math.max(0, Math.min(1,fraction)));
  if(kind===2) {
    if(before?.cols!==cols) {
      before=new Screen(cols,1); after=new Screen(cols,1);
      before.fill(0,0,cols,1,'-'); after.fill(0,0,cols,1,'+');
    }
    const mask=composeTransition(before,after,t,{transition:'wipe'});
    const split=mask.ch.indexOf('-');
    return new Uint32Array([split<0?cols:split,255]).buffer;
  }
  const opacity=lerpColor(hex('000000'),hex('ffffff'),Math.abs(t*2-1))&255;
  return new Uint32Array([t>=0.5?cols:0,opacity]).buffer;
};
