// Test-only host key. Reject any unusable generated fixture before binding
// the local server. No caller key, known host or trust setting is consulted.
import {createHash} from 'node:crypto';
export function fixtureKey(utils){
    for(let attempt=0;attempt<4;++attempt){
        const pair=utils.generateKeyPairSync('ed25519');
        const parsed=utils.parseKey(pair.private);
        if(!parsed||typeof parsed.getPublicSSH!=='function')continue;
        const wire=Buffer.from(pair.public.trim().split(/\s+/)[1],'base64');
        if(!wire.length||!wire.equals(parsed.getPublicSSH()))continue;
        return {key:pair.private,fp:'SHA256:'+createHash('sha256').update(wire).digest('base64').replace(/=+$/,'')};
    }
    throw Error('Unable to initialize a verified test host key');
}
