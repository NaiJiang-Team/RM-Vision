# v0.9.0 无屏幕自启动

先确认 APP 已安装、`/maixapp/apps/app.info` 已注册 `[robocup_vision_maix]`，且手动运行已验证相机和接线。通过 SSH 使用官方 Launcher 的 `/maixapp/auto_start.txt`，按需保存原内容供回滚。当前板审查时该文件不存在。

```sh
cd /maixapp
grep -Fx '[robocup_vision_maix]' apps/app.info || exit 1
if [ -f auto_start.txt ]; then cp -p auto_start.txt auto_start.before-robocup; fi
printf '%s' robocup_vision_maix > auto_start.robocup-tmp
mv auto_start.robocup-tmp auto_start.txt
sync
reboot
```

重新登录后检查日志中的 `NATIVE`、`CAMERA state=LIVE` 和 `VISION`。`main.sh` 负责异常退出后的拉起，并在每次拉起时保留上一段日志。取消时恢复备份；若原来没有启动项，只删除当前由本次设置生成的 `auto_start.txt`。升级后检查配置，尤其是 UART 是否仍明确启用。

本次 Lite 固件通过 Launcher 直接调用可执行文件并传入 `auto_start`，即使注册表显示 `exec=main.sh`。原生入口识别该参数，找到安装目录并转入同一 `main.sh`；直接运行且未指定配置时也会从可执行文件所在目录读取 `field.yml`。

[Sipeed 无屏幕自动启动配置](https://wiki.sipeed.com/maixpy/doc/en/basic/auto_start.html)
