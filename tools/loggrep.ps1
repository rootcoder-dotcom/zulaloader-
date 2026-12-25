# log grep: fps/perf/vis/hk/hata/cikis satirlari (son 30)
Select-String -Path 'C:\zula\overlay.log' -Pattern '\[fps\]|\[perf\]|\[vis\]|\[hk\] INSERT|\[hata\]|\[cikis\]|\[menu\]' |
    Select-Object -Last 30 | ForEach-Object { $_.Line }
