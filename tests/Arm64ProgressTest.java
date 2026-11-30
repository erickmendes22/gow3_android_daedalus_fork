import ro.cobrabm.fexdroid.Arm64Progress;
public final class Arm64ProgressTest {
    private static void expect(int actual,int expected) {
        if(actual!=expected) throw new AssertionError(actual+" != "+expected);
    }
    public static void main(String[] args) {
        Arm64Progress p=new Arm64Progress();
        expect(p.update("BBR-PROGRESS scan 0 1"),-1);
        expect(p.update("BBR-PROGRESS scan 1 1"),1);
        expect(p.update("BBR-PROGRESS discover 1 2"),2);
        expect(p.update("BBR-PROGRESS compile 50 100"),50);
        expect(p.update("BBR-PROGRESS compile 25 100"),-1);
        expect(p.update("BBR-PROGRESS compile 101 100"),-1);
        expect(p.update("BBR-PROGRESS compile 100 100"),96);
        expect(p.update("BBR-PROGRESS link 3 3"),98);
        expect(p.update("BBR-PROGRESS done 1 1"),99);
        expect(p.update("BBR-DONE 0"),-1);
        expect(p.update("AOT: validated ARM64 cache CUSA01715 01.00"),-1);
        System.out.println("ARM64 progress: monotone compiler counters, 100 reserved for validation");
    }
}
