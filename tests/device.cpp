// Test device initialization, silent output, queue and cleanup without playing a note.
#include "playback.hpp"
#include <iostream>
int main() {
    relay::AudioPlayer player;
    player.enabled = true;
    player.submit("SyncTERM:A;Synth;S=2;W=SILENCE;T=50");
    player.submit("SyncTERM:A;Queue;S=2;C=2");
    Sleep(500);
    player.silence();
    if (player.failed)
        return 1;
    std::cout << "PASS Windows waveOut silent buffer test\n";
}
