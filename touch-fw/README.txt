Прошивки тачскрина GSL1680 в репозиторий не входят (это фирменные данные производителя).
Firmware blobs of the GSL1680 touch controller are NOT included (vendor data).

Откуда взять / Where to get them: из стокового ядра планшета (массив {u32 offset; u32 val}, формат ждёт mainline silead.c).
Для этого планшета hw_info=b4M240 -> вариант id48 (DFL_107a_M); положить как touch-fw/builtin/silead/gsl1680-zh960.fw
(его читает scripts/build_test_boot.sh) / extracted from the stock kernel; put the chosen one at touch-fw/builtin/silead/gsl1680-zh960.fw.
