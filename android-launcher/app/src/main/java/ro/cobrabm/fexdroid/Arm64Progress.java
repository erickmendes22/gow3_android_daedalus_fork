package ro.cobrabm.fexdroid;

/** Maps the compiler's real work counters onto a monotone 0..99 display.
 *  100 is reserved for the separately verified successful launcher exit. */
public final class Arm64Progress {
    private int percent;
    public int update(String line) {
        String[] words=line.trim().split("\\s+");
        if (words.length!=4 || !"BBR-PROGRESS".equals(words[0])) return -1;
        int start, end;
        switch(words[1]) {
            case "scan": start=0; end=1; break;
            case "discover": start=1; end=3; break;
            case "lift": start=3; end=5; break;
            case "compile": start=5; end=96; break;
            case "variants": start=96; end=97; break;
            case "link": start=97; end=98; break;
            case "json": start=98; end=99; break;
            case "done": start=99; end=99; break;
            default: return -1;
        }
        try {
            long done=Long.parseLong(words[2]), total=Long.parseLong(words[3]);
            if (done<0 || total<=0 || done>total) return -1;
            int next=Math.min(99,start+(int)((end-start)*(double)done/total));
            if (next<=percent) return -1;
            percent=next;
            return percent;
        } catch(NumberFormatException bad) { return -1; }
    }
}
