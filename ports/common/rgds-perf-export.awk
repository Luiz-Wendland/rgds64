# POSIX awk: no Python or extra packages on BananaOS. Diagnostic report,
# not an automatic certification of a matched benchmark.
function parse(  i,k,v,p) {
    for(k in kv)delete kv[k]
    for(i=2;i<=NF;i++){
        p=index($i,"=")
        if(!p)continue
        k=substr($i,1,p-1);v=substr($i,p+1)
        kv[k]=v
    }
}
function safe(v){return v ~ /^[a-zA-Z0-9_.:/+-]+$/ ? v : "N/D"}
function numeric(v){return v ~ /^-?[0-9]+([.][0-9]+)?$/}
function valid(k){return numeric(kv[k])&&kv[k]+0>=0}
function num(v){return numeric(v)&&v+0>=0?v+0:"null"}
function nstr(v){return v=="null"?"N/D":sprintf("%.2f",v)}
function ratio(a,b){return b>0?a/b:"null"}
function jsonstr(v){return "\"" safe(v) "\""}
function emit(k,v,last){printf "  \"%s\": %s%s\n",k,v,last?"":"," > json}
BEGIN{
    csv=output "/performance.csv";json=output "/performance.json";md=output "/performance.md"
    fields="epoch window level area elapsed_s swaps swap_fps ticks tick_hz interval_p95_ms interval_max_ms intervals late_intervals cpu_pct_one_core rss_mib cpu_khz gpu_hz temp_mc gpu_fragment_pct gpu_vertex_tiler_pct gpu_status gpu_clients gpu_fds gpu_missing gpu_frag_delta_ns gpu_tiler_delta_ns gpu_sample_s gpu_profile_state host_work_ms fast3d_host_ms pace_ms present_setup_ms swap_ms between_ms pcm_frames render_calls draw_batches triangles vertex_bytes texture_hits texture_misses texture_reuses texture_evictions swap_target tick_target drawable flags filter strength cpu_governor gpu_governor cpu_min_khz cpu_max_khz trace"
    nf=split(fields,cols," ")
    for(i=1;i<=nf;i++)printf "%s%s",i==1?"":",",cols[i] > csv
    print "" > csv
    start_temp=-1;hash=firmware=board=trace=profile="N/D"
    audio_fail=audio_stall=audio_drop=-1;gpu_reasons=""
}
/^\[bananapanels\]/{
    if($0 ~ /EGL on GBM: 0([^0-9]|$)/)egl=1
    if($0 ~ /gbm surface [0-9]+x[0-9]+/)gbm=1
    if($0 ~ /failed|zero-copy given up/)panel_errors++
}
/^\[rgds-perf\] session /{
    parse();sessions++
    hash=safe(kv["binary_sha256"]);firmware=safe(kv["firmware"])
    board=safe(kv["board"]);trace=safe(kv["trace"]);profile=safe(kv["gpu_profile"])
    if(valid("temp_start_mc"))start_temp=kv["temp_start_mc"]/1000
}
/^\[rgds-audio\] close /{
    parse()
    if(valid("failures"))audio_fail=kv["failures"]+0
    if(valid("stalls"))audio_stall=kv["stalls"]+0
    if(valid("dropped"))audio_drop=kv["dropped"]+0
}
/^\[rgds-throughput\] result /{
    parse();throughput_status=safe(kv["status"]);throughput_fps=num(kv["poses_per_second"])
    throughput_s=num(kv["seconds"]);throughput_poses=num(kv["poses"])
    throughput_level=safe(kv["level"]);throughput_area=safe(kv["area"])
}
/^\[rgds-perf\] level=/{
    parse()
    if(kv["schema"]!="2"||!valid("epoch")||!valid("elapsed_s")||kv["elapsed_s"]<=0||!valid("window")||!valid("swaps")||!valid("ticks")){malformed++;next}
    for(i=1;i<=nf;i++)printf "%s%s",i==1?"":",",safe(kv[cols[i]]) > csv
    print "" > csv
    e=kv["epoch"];dt=kv["elapsed_s"]+0
    if(!(e in windows)){epochs[++ec]=e;level[e]=safe(kv["level"]);area[e]=safe(kv["area"])
        mode[e]=safe(kv["swap_target"]) "/" safe(kv["tick_target"])
        flags[e]=kv["flags"]+0;governor[e]=safe(kv["cpu_governor"]) "/" safe(kv["gpu_governor"])}
    if(kv["window"]+0!=windows[e]+1)bad[e]=1
    if(level[e]!=kv["level"]||area[e]!=kv["area"]||mode[e]!=kv["swap_target"] "/" kv["tick_target"]||
       flags[e]!=kv["flags"]+0||governor[e]!=kv["cpu_governor"] "/" kv["gpu_governor"])bad[e]=1
    if(dt<1||dt>2)bad[e]=1
    windows[e]++;total_windows++;sec[e]+=dt
    swaps[e]+=kv["swaps"]+0;ticks[e]+=kv["ticks"]+0
    if(valid("intervals"))intervals[e]+=kv["intervals"]+0
    if(valid("late_intervals"))late[e]+=kv["late_intervals"]+0
    if(valid("interval_max_ms")&&kv["interval_max_ms"]+0>worst[e])worst[e]=kv["interval_max_ms"]+0
    if(valid("interval_p95_ms")&&kv["interval_p95_ms"]+0>worstp95[e])worstp95[e]=kv["interval_p95_ms"]+0
    if(valid("cpu_pct_one_core")){cpu[e]+=dt*kv["cpu_pct_one_core"];cpu_s[e]+=dt}
    if(valid("rss_mib")){rss[e]+=dt*kv["rss_mib"];rss_s[e]+=dt}
    if(valid("temp_mc")){if(!temp_n[e])first_temp[e]=kv["temp_mc"]/1000
        last_temp[e]=kv["temp_mc"]/1000;if(last_temp[e]>peak_temp[e])peak_temp[e]=last_temp[e];temp_n[e]++}
    if(valid("gpu_fragment_pct")&&valid("gpu_vertex_tiler_pct")){
        gt=valid("gpu_sample_s")&&kv["gpu_sample_s"]>0?kv["gpu_sample_s"]+0:dt
        frag[e]+=gt*kv["gpu_fragment_pct"];tiler[e]+=gt*kv["gpu_vertex_tiler_pct"];gpu_s[e]+=gt;gpu_n[e]++
    }else reasons[safe(kv["gpu_status"])]++
    if(valid("host_work_ms")){work[e]+=kv["swaps"]*kv["host_work_ms"];work_n[e]+=kv["swaps"]}
    if(valid("present_setup_ms")){comp[e]+=kv["swaps"]*kv["present_setup_ms"];comp_n[e]+=kv["swaps"]}
    if(valid("swap_ms")){sw[e]+=kv["swaps"]*kv["swap_ms"];sw_n[e]+=kv["swaps"]}
    if(valid("pace_ms")){pace[e]+=kv["swaps"]*kv["pace_ms"];pace_n[e]+=kv["swaps"]}
    if(valid("fast3d_host_ms")&&valid("render_calls")){fast[e]+=kv["render_calls"]*kv["fast3d_host_ms"];fast_n[e]+=kv["render_calls"]}
    if(kv["trace"]=="full"&&valid("render_calls")){renders[e]+=kv["render_calls"];batches[e]+=kv["draw_batches"];triangles[e]+=kv["triangles"];bytes[e]+=kv["vertex_bytes"];hits[e]+=kv["texture_hits"];misses[e]+=kv["texture_misses"];evictions[e]+=kv["texture_evictions"]}
    if(level[e]+0>0&&area[e]+0>0&&sec[e]>longest){longest=sec[e];best=e}
}
END{
    if(!sessions&&!throughput_status){print "No performance session" > md;print "{}" > json;exit}
    gate=(sessions==1&&longest>=65&&start_temp>=0&&start_temp<50&&egl&&gbm&&!panel_errors&&!malformed&&!bad[best]&&int(flags[best]/64)%2==0)?"candidate_segment":"diagnostic_only"
    print "{" > json
    emit("schema",1);emit("binary_sha256",jsonstr(hash));emit("firmware",jsonstr(firmware))
    emit("board",jsonstr(board));emit("trace",jsonstr(trace));emit("gpu_profile",jsonstr(profile))
    emit("status",jsonstr(gate));emit("windows",total_windows+0);emit("longest_epoch",best==""?"null":best+0)
    emit("longest_seconds",longest+0);emit("level",best==""?"null":level[best]+0);emit("area",best==""?"null":area[best]+0)
    emit("swap_fps",ratio(swaps[best],sec[best]));emit("tick_hz",ratio(ticks[best],sec[best]))
    emit("worst_window_p95_ms",sec[best]?worstp95[best]+0:"null");emit("worst_interval_ms",sec[best]?worst[best]+0:"null")
    emit("late_pct",ratio(100*late[best],intervals[best]))
    emit("cpu_pct_one_core",ratio(cpu[best],cpu_s[best]));emit("rss_mib",ratio(rss[best],rss_s[best]))
    emit("start_temp_c",num(start_temp));emit("peak_epoch_temp_c",temp_n[best]?peak_temp[best]:"null")
    emit("gpu_fragment_pct_valid_windows",ratio(frag[best],gpu_s[best]));emit("gpu_vertex_tiler_pct_valid_windows",ratio(tiler[best],gpu_s[best]));emit("gpu_valid_windows",gpu_n[best]+0)
    emit("host_work_ms",ratio(work[best],work_n[best]));emit("fast3d_host_ms",ratio(fast[best],fast_n[best]))
    emit("compose_ms",ratio(comp[best],comp_n[best]));emit("swap_ms",ratio(sw[best],sw_n[best]));emit("pace_ms",ratio(pace[best],pace_n[best]))
    emit("batches_per_render",ratio(batches[best],renders[best]));emit("triangles_per_render",ratio(triangles[best],renders[best]));emit("vertex_bytes_per_render",ratio(bytes[best],renders[best]))
    emit("texture_hits_per_render",ratio(hits[best],renders[best]));emit("texture_misses_per_render",ratio(misses[best],renders[best]));emit("texture_evictions_per_render",ratio(evictions[best],renders[best]))
    emit("audio_failures",num(audio_fail));emit("audio_stalls",num(audio_stall));emit("pcm_dropped",num(audio_drop))
    emit("panel_errors",panel_errors+0);emit("malformed_windows",malformed+0)
    emit("throughput_status",jsonstr(throughput_status));emit("throughput_poses_per_second",throughput_status?throughput_fps:"null")
    emit("throughput_seconds",throughput_status?throughput_s:"null");emit("throughput_poses",throughput_status?throughput_poses:"null",1)
    print "}" > json
    print "# RGDS64 performance\n\nBuild: `" hash "`  \nFirmware: " firmware " / " board "  \nCapture: " trace " / " gate "\n" > md
    print "Longest recorded gameplay epoch: " longest+0 " s (level " safe(level[best]) ", area " safe(area[best]) "). This is a diagnostic summary, not a matched A/B result.\n" > md
    print "| Metric | Value |\n|---|---:|" > md
    print "| Completed swaps/s | " nstr(ratio(swaps[best],sec[best])) " |\n| Game ticks/s | " nstr(ratio(ticks[best],sec[best])) " |" > md
    print "| Worst window P95 / max (ms) | " nstr(sec[best]?worstp95[best]:"null") " / " nstr(sec[best]?worst[best]:"null") " |\n| Late intervals (%) | " nstr(ratio(100*late[best],intervals[best])) " |" > md
    print "| CPU (one core %) | " nstr(ratio(cpu[best],cpu_s[best])) " |\n| RSS (MiB) | " nstr(ratio(rss[best],rss_s[best])) " |" > md
    print "| GPU fragment / vertex-tiler (% valid windows) | " nstr(ratio(frag[best],gpu_s[best])) " / " nstr(ratio(tiler[best],gpu_s[best])) " (" gpu_n[best]+0 "/" windows[best]+0 ") |" > md
    print "| Start / peak temperature (C) | " nstr(num(start_temp)) " / " nstr(temp_n[best]?peak_temp[best]:"null") " |" > md
    print "| Host work / Fast3D / compose / swap / wait (ms) | " nstr(ratio(work[best],work_n[best])) " / " nstr(ratio(fast[best],fast_n[best])) " / " nstr(ratio(comp[best],comp_n[best])) " / " nstr(ratio(sw[best],sw_n[best])) " / " nstr(ratio(pace[best],pace_n[best])) " |" > md
    print "| Batches / triangles / vertex bytes per render | " nstr(ratio(batches[best],renders[best])) " / " nstr(ratio(triangles[best],renders[best])) " / " nstr(ratio(bytes[best],renders[best])) " |" > md
    print "| Audio failures / stalls / dropped PCM | " nstr(num(audio_fail)) " / " nstr(num(audio_stall)) " / " nstr(num(audio_drop)) " |" > md
    print "| GBM startup / logged panel errors | " (egl&&gbm?"yes":"unverified") " / " panel_errors+0 " |\n" > md
    if(throughput_status)print "## Frozen-scene throughput\n\n" throughput_status ": " nstr(throughput_fps) " rendered poses/s over " nstr(throughput_s) " s, level " throughput_level ", area " throughput_area ". No swaps or game ticks.\n" > md
    print "## GPU unavailable reasons\n" > md
    for(k in reasons)print "- " k ": " reasons[k] " windows" > md
    print "\n## Epochs\n\n| Epoch | Level/area | Seconds | Swaps/s | Ticks/s |\n|---|---|---:|---:|---:|" > md
    for(i=1;i<=ec;i++){e=epochs[i];print "| " e " | " level[e] "/" area[e] " | " nstr(sec[e]) " | " nstr(ratio(swaps[e],sec[e])) " | " nstr(ratio(ticks[e],sec[e])) " |" > md}
    print "\nSwaps are not physical flips or unique frames. Missing values are N/D. For matched A/B use banana-perf-report.py and the raw logs." > md
}
