TH_ALL = """coop_fs_all_b02 coop_fs_all_b04 coop_fs_all_n04 coop_fs_all_n10 coop_fs_all_n15 coop_fs_front_b03
coop_fs_front_n10 coop_fs_front_n15 coop_fs_gv_n22 coop_fs_gv_n22_ps3 coop_fs_k_b00 coop_fs_k_b01 coop_fs_k_cg00
coop_fs_k_cg01 coop_fs_k_ch00 coop_fs_k_ch01 coop_fs_k_n00 coop_fs_k_n01 coop_fs_k_n02 coop_fs_k_n03 coop_fs_k_n04""".split()
T04 = """coop_bs_d_ch coop_bs_d_ch01 coop_bs_d_n01 coop_bs_d_n05 coop_bs_d_n07 coop_bs_d_n10 coop_bs_d_n13 coop_bs_d_n21
coop_bs_d_n24 coop_fs_bv_b01 coop_fs_g_ch01 coop_fs_g_n09 coop_fs_g_n10 coop_MissingCamshot coop_MissingCamshot01
coop_z03 coop_z05 coop_z06""".split()
T01 = "coop_bs_d_ch coop_bs_d_ch01 coop_bs_d_n05 coop_bs_d_n10 coop_fs_bv_b01 coop_fs_g_n10 coop_z06".split()
T03 = ["coop_fs_front_b07"]
BC = [l.strip()[:-5] for l in open("bc12_disable.txt") if l.strip()]
V = {"theater_04_rb2": TH_ALL + T04, "theater_01_rb2": TH_ALL + T01, "theater_03_rb1": TH_ALL + T03,
     "theater_03_rb2": TH_ALL + T03, "big_club_12_rb1": BC}
