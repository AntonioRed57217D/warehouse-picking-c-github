#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define MAX_AISLES 6
#define MAX_SHELVES 8
#define MAX_NAME 48
#define AISLE_SPACING 3.0
#define SHELF_SPACING 2.0
#define WALK_SPEED 1.2
#define PICK_TIME_SEC 15.0

typedef struct {
    int id;
    char name[MAX_NAME];
    int aisle;
    int shelf;
    double weight_kg;
    double volume_l;
} Product;

typedef struct {
    int product_id;
    int quantity;
} OrderItem;

typedef struct {
    int order_id;
    OrderItem *items;
    int item_count;
    int item_cap;
    double total_weight;
    double total_volume;
} Order;

typedef struct {
    double max_weight_kg;
    double max_volume_l;
} PickerConstraints;

typedef struct {
    int batch_id;
    int *order_ids;
    int order_count;
    double total_weight;
    double total_volume;
} Batch;

typedef struct {
    int product_id;
    int aisle;
    int shelf;
    int total_qty;
} PickStop;

typedef struct {
    int i;
    int j;
    double saving;
} SavingPair;

static double manhattan_dist(int a1, int s1, int a2, int s2) {
    int da = (a1 > a2) ? (a1 - a2) : (a2 - a1);
    int ds = (s1 > s2) ? (s1 - s2) : (s2 - s1);
    return da * AISLE_SPACING + ds * SHELF_SPACING;
}

static const Product *find_product(const Product *catalog, int count, int id) {
    for (int i = 0; i < count; i++) {
        if (catalog[i].id == id) return &catalog[i];
    }
    return NULL;
}

static Product *load_products_csv(const char *path, int *out_count) {
    FILE *fp = fopen(path, "r");
    if (!fp) {
        fprintf(stderr, "Error: cannot open %s\n", path);
        return NULL;
    }
    char line[256];
    if (!fgets(line, sizeof(line), fp)) { fclose(fp); return NULL; } /* skip header */

    Product *list = NULL;
    int count = 0, cap = 0;
    while (fgets(line, sizeof(line), fp)) {
        Product p;
        if (sscanf(line, "%d,%47[^,],%d,%d,%lf,%lf",
                   &p.id, p.name, &p.aisle, &p.shelf, &p.weight_kg, &p.volume_l) == 6) {
            if (count == cap) {
                cap = (cap == 0) ? 32 : cap * 2;
                list = (Product *)realloc(list, (size_t)cap * sizeof(Product));
            }
            list[count++] = p;
        }
    }
    fclose(fp);
    *out_count = count;
    return list;
}

static Order *load_orders_csv(const char *path, const Product *catalog,
                              int pcount, int *out_count) {
    FILE *fp = fopen(path, "r");
    if (!fp) {
        fprintf(stderr, "Error: cannot open %s\n", path);
        return NULL;
    }
    char line[256];
    if (!fgets(line, sizeof(line), fp)) { fclose(fp); return NULL; } /* skip header */

    Order *orders = NULL;
    int ocount = 0, ocap = 0;

    while (fgets(line, sizeof(line), fp)) {
        int oid, pid, qty;
        if (sscanf(line, "%d,%d,%d", &oid, &pid, &qty) != 3) continue;

        int idx = -1;
        if (ocount > 0 && orders[ocount - 1].order_id == oid) {
            idx = ocount - 1;
        } else {
            for (int i = 0; i < ocount; i++) {
                if (orders[i].order_id == oid) { idx = i; break; }
            }
        }
        if (idx < 0) {
            if (ocount == ocap) {
                ocap = (ocap == 0) ? 128 : ocap * 2;
                orders = (Order *)realloc(orders, (size_t)ocap * sizeof(Order));
            }
            idx = ocount++;
            orders[idx].order_id = oid;
            orders[idx].items = NULL;
            orders[idx].item_count = 0;
            orders[idx].item_cap = 0;
            orders[idx].total_weight = 0.0;
            orders[idx].total_volume = 0.0;
        }

        Order *ord = &orders[idx];
        if (ord->item_count == ord->item_cap) {
            ord->item_cap = (ord->item_cap == 0) ? 4 : ord->item_cap * 2;
            ord->items = (OrderItem *)realloc(ord->items,
                                              (size_t)ord->item_cap * sizeof(OrderItem));
        }
        ord->items[ord->item_count].product_id = pid;
        ord->items[ord->item_count].quantity = qty;
        ord->item_count++;

        const Product *p = find_product(catalog, pcount, pid);
        if (p) {
            ord->total_weight += p->weight_kg * qty;
            ord->total_volume += p->volume_l * qty;
        }
    }
    fclose(fp);
    *out_count = ocount;
    return orders;
}

static void map_warehouse_grid(int grid[MAX_AISLES][MAX_SHELVES],
                               const Product *catalog, int count) {
    for (int a = 0; a < MAX_AISLES; a++)
        for (int s = 0; s < MAX_SHELVES; s++)
            grid[a][s] = 0;

    for (int i = 0; i < count; i++) {
        if (catalog[i].aisle >= 0 && catalog[i].aisle < MAX_AISLES &&
            catalog[i].shelf >= 0 && catalog[i].shelf < MAX_SHELVES) {
            grid[catalog[i].aisle][catalog[i].shelf] = catalog[i].id;
        }
    }
}

static int cmp_order_weight_desc(const void *a, const void *b) {
    const Order *oa = (const Order *)a;
    const Order *ob = (const Order *)b;
    if (ob->total_weight > oa->total_weight) return 1;
    if (ob->total_weight < oa->total_weight) return -1;
    return 0;
}

static Batch *create_batches(const Order *orders, int order_count,
                             PickerConstraints limit, int *out_batch_count,
                             int *out_skipped) {
    Order *sorted = (Order *)malloc((size_t)order_count * sizeof(Order));
    memcpy(sorted, orders, (size_t)order_count * sizeof(Order));
    qsort(sorted, (size_t)order_count, sizeof(Order), cmp_order_weight_desc);

    Batch *batches = NULL;
    int bcount = 0, bcap = 0, skipped = 0;

    for (int i = 0; i < order_count; i++) {
        if (sorted[i].total_weight > limit.max_weight_kg ||
            sorted[i].total_volume > limit.max_volume_l) {
            skipped++;
            continue;
        }
        int placed = 0;
        for (int b = 0; b < bcount; b++) {
            if (batches[b].total_weight + sorted[i].total_weight <= limit.max_weight_kg &&
                batches[b].total_volume + sorted[i].total_volume <= limit.max_volume_l) {
                int n = batches[b].order_count;
                batches[b].order_ids = (int *)realloc(batches[b].order_ids,
                                                      (size_t)(n + 1) * sizeof(int));
                batches[b].order_ids[n] = sorted[i].order_id;
                batches[b].order_count++;
                batches[b].total_weight += sorted[i].total_weight;
                batches[b].total_volume += sorted[i].total_volume;
                placed = 1;
                break;
            }
        }
        if (!placed) {
            if (bcount == bcap) {
                bcap = (bcap == 0) ? 64 : bcap * 2;
                batches = (Batch *)realloc(batches, (size_t)bcap * sizeof(Batch));
            }
            batches[bcount].batch_id = bcount + 1;
            batches[bcount].order_ids = (int *)malloc(sizeof(int));
            batches[bcount].order_ids[0] = sorted[i].order_id;
            batches[bcount].order_count = 1;
            batches[bcount].total_weight = sorted[i].total_weight;
            batches[bcount].total_volume = sorted[i].total_volume;
            bcount++;
        }
    }
    free(sorted);
    *out_batch_count = bcount;
    *out_skipped = skipped;
    return batches;
}

static PickStop *collect_stops(const int *order_ids, int id_count,
                               const Order *orders, int order_count,
                               const Product *catalog, int pcount,
                               int *out_stop_count) {
    PickStop *stops = NULL;
    int scount = 0;

    for (int k = 0; k < id_count; k++) {
        const Order *ord = NULL;
        int target = order_ids[k];
        /* Fast direct-index check for sequential IDs, fallback to linear scan */
        if (order_count > 0) {
            int guess = target - orders[0].order_id;
            if (guess >= 0 && guess < order_count && orders[guess].order_id == target) {
                ord = &orders[guess];
            }
        }
        if (!ord) {
            for (int o = 0; o < order_count; o++) {
                if (orders[o].order_id == target) { ord = &orders[o]; break; }
            }
        }
        if (!ord) continue;

        for (int j = 0; j < ord->item_count; j++) {
            int pid = ord->items[j].product_id;
            int qty = ord->items[j].quantity;
            int found = -1;
            for (int s = 0; s < scount; s++) {
                if (stops[s].product_id == pid) { found = s; break; }
            }
            if (found >= 0) {
                stops[found].total_qty += qty;
            } else {
                const Product *p = find_product(catalog, pcount, pid);
                if (!p) continue;
                stops = (PickStop *)realloc(stops, (size_t)(scount + 1) * sizeof(PickStop));
                stops[scount].product_id = p->id;
                stops[scount].aisle = p->aisle;
                stops[scount].shelf = p->shelf;
                stops[scount].total_qty = qty;
                scount++;
            }
        }
    }
    *out_stop_count = scount;
    return stops;
}

static double route_nearest_neighbor(const PickStop *stops, int n, int *route_idx) {
    int *visited = (int *)calloc((size_t)n, sizeof(int));
    int cur_a = 0, cur_s = 0;
    double total_dist = 0.0;

    for (int step = 0; step < n; step++) {
        int best = -1;
        double best_d = 1e18;
        for (int i = 0; i < n; i++) {
            if (!visited[i]) {
                double d = manhattan_dist(cur_a, cur_s, stops[i].aisle, stops[i].shelf);
                if (d < best_d) { best_d = d; best = i; }
            }
        }
        visited[best] = 1;
        route_idx[step] = best;
        total_dist += best_d;
        cur_a = stops[best].aisle;
        cur_s = stops[best].shelf;
    }
    total_dist += manhattan_dist(cur_a, cur_s, 0, 0);
    free(visited);
    return total_dist;
}

static int cmp_saving_desc(const void *a, const void *b) {
    const SavingPair *sa = (const SavingPair *)a;
    const SavingPair *sb = (const SavingPair *)b;
    if (sb->saving > sa->saving) return 1;
    if (sb->saving < sa->saving) return -1;
    return 0;
}

static double tour_distance(const PickStop *stops, const int *order, int n) {
    if (n == 0) return 0.0;
    double d = manhattan_dist(0, 0, stops[order[0]].aisle, stops[order[0]].shelf);
    for (int i = 0; i < n - 1; i++) {
        d += manhattan_dist(stops[order[i]].aisle, stops[order[i]].shelf,
                            stops[order[i + 1]].aisle, stops[order[i + 1]].shelf);
    }
    d += manhattan_dist(stops[order[n - 1]].aisle, stops[order[n - 1]].shelf, 0, 0);
    return d;
}

static double route_savings(const PickStop *stops, int n, int *route_idx) {
    if (n <= 1) {
        if (n == 1) route_idx[0] = 0;
        return tour_distance(stops, route_idx, n);
    }

    int max_pairs = n * (n - 1) / 2;
    SavingPair *pairs = (SavingPair *)malloc((size_t)max_pairs * sizeof(SavingPair));
    int pcount = 0;
    for (int i = 0; i < n; i++) {
        double di = manhattan_dist(0, 0, stops[i].aisle, stops[i].shelf);
        for (int j = i + 1; j < n; j++) {
            double dj = manhattan_dist(0, 0, stops[j].aisle, stops[j].shelf);
            double dij = manhattan_dist(stops[i].aisle, stops[i].shelf,
                                        stops[j].aisle, stops[j].shelf);
            pairs[pcount].i = i;
            pairs[pcount].j = j;
            pairs[pcount].saving = di + dj - dij;
            pcount++;
        }
    }
    qsort(pairs, (size_t)pcount, sizeof(SavingPair), cmp_saving_desc);

    int *deg = (int *)calloc((size_t)n, sizeof(int));
    int *adj1 = (int *)malloc((size_t)n * sizeof(int));
    int *adj2 = (int *)malloc((size_t)n * sizeof(int));
    int *comp = (int *)malloc((size_t)n * sizeof(int));
    for (int i = 0; i < n; i++) { adj1[i] = -1; adj2[i] = -1; comp[i] = i; }

    int edges = 0;
    for (int k = 0; k < pcount && edges < n - 1; k++) {
        int u = pairs[k].i, v = pairs[k].j;
        if (deg[u] < 2 && deg[v] < 2 && comp[u] != comp[v]) {
            if (adj1[u] == -1) adj1[u] = v; else adj2[u] = v;
            if (adj1[v] == -1) adj1[v] = u; else adj2[v] = u;
            deg[u]++; deg[v]++;
            int old_c = comp[v], new_c = comp[u];
            for (int m = 0; m < n; m++) if (comp[m] == old_c) comp[m] = new_c;
            edges++;
        }
    }

    int start = 0;
    for (int i = 0; i < n; i++) if (deg[i] == 1) { start = i; break; }

    int prev = -1, cur = start;
    for (int step = 0; step < n; step++) {
        route_idx[step] = cur;
        int next = (adj1[cur] != prev) ? adj1[cur] : adj2[cur];
        prev = cur;
        cur = next;
    }

    free(pairs); free(deg); free(adj1); free(adj2); free(comp);
    return tour_distance(stops, route_idx, n);
}

static double estimate_time_min(double dist_m, int stop_count) {
    return (dist_m / WALK_SPEED + stop_count * PICK_TIME_SEC) / 60.0;
}

int main(int argc, char **argv) {
    const char *prod_path = (argc > 1) ? argv[1] : "data/products.csv";
    const char *ord_path  = (argc > 2) ? argv[2] : "data/orders_1000.csv";
    const char *json_out  = (argc > 3) ? argv[3] : "web/results_1000.json";

    clock_t t0 = clock();

    int pcount = 0, ocount = 0;
    Product *catalog = load_products_csv(prod_path, &pcount);
    if (!catalog) return 1;
    Order *orders = load_orders_csv(ord_path, catalog, pcount, &ocount);
    if (!orders) { free(catalog); return 1; }

    int grid[MAX_AISLES][MAX_SHELVES];
    map_warehouse_grid(grid, catalog, pcount);

    PickerConstraints limit = {25.0, 60.0};

    /* 1. Single-Order Baseline */
    double single_dist = 0.0, single_time = 0.0;
    int single_stops = 0;
    for (int i = 0; i < ocount; i++) {
        int id = orders[i].order_id;
        int scount = 0;
        PickStop *stops = collect_stops(&id, 1, orders, ocount, catalog, pcount, &scount);
        int *route = (int *)malloc((size_t)scount * sizeof(int));
        double d = route_nearest_neighbor(stops, scount, route);
        single_dist += d;
        single_time += estimate_time_min(d, scount);
        single_stops += scount;
        free(route);
        free(stops);
    }

    /* 2. Constrained FFD Batching + NN vs. Savings */
    int bcount = 0, skipped = 0;
    Batch *batches = create_batches(orders, ocount, limit, &bcount, &skipped);

    double nn_dist = 0.0, nn_time = 0.0;
    double sav_dist = 0.0, sav_time = 0.0;
    int batch_stops = 0;

    FILE *jf = fopen(json_out, "w");
    if (jf) {
        fprintf(jf, "{\n  \"sample_batches\": [\n");
    }

    int sample_limit = (bcount < 20) ? bcount : 20;
    for (int b = 0; b < bcount; b++) {
        int scount = 0;
        PickStop *stops = collect_stops(batches[b].order_ids, batches[b].order_count,
                                        orders, ocount, catalog, pcount, &scount);
        int *r_nn = (int *)malloc((size_t)scount * sizeof(int));
        int *r_sav = (int *)malloc((size_t)scount * sizeof(int));

        double d_nn = route_nearest_neighbor(stops, scount, r_nn);
        double d_sav = route_savings(stops, scount, r_sav);
        double t_nn = estimate_time_min(d_nn, scount);
        double t_sav = estimate_time_min(d_sav, scount);

        nn_dist += d_nn;   nn_time += t_nn;
        sav_dist += d_sav; sav_time += t_sav;
        batch_stops += scount;

        if (jf && b < sample_limit) {
            fprintf(jf, "    {\"batch_id\": %d, \"orders\": [", batches[b].batch_id);
            for (int k = 0; k < batches[b].order_count; k++) {
                fprintf(jf, "%d%s", batches[b].order_ids[k],
                        (k + 1 < batches[b].order_count) ? ", " : "");
            }
            fprintf(jf, "], \"weight_kg\": %.2f, \"volume_l\": %.2f, \"stops\": %d, "
                        "\"nn_dist\": %.1f, \"sav_dist\": %.1f, \"nn_route\": [",
                    batches[b].total_weight, batches[b].total_volume, scount, d_nn, d_sav);
            for (int s = 0; s < scount; s++) {
                PickStop *st = &stops[r_nn[s]];
                fprintf(jf, "{\"id\":%d,\"a\":%d,\"s\":%d,\"q\":%d}%s",
                        st->product_id, st->aisle, st->shelf, st->total_qty,
                        (s + 1 < scount) ? "," : "");
            }
            fprintf(jf, "], \"sav_route\": [");
            for (int s = 0; s < scount; s++) {
                PickStop *st = &stops[r_sav[s]];
                fprintf(jf, "{\"id\":%d,\"a\":%d,\"s\":%d,\"q\":%d}%s",
                        st->product_id, st->aisle, st->shelf, st->total_qty,
                        (s + 1 < scount) ? "," : "");
            }
            fprintf(jf, "]}%s\n", (b + 1 < sample_limit) ? "," : "");
        }

        free(r_nn); free(r_sav); free(stops);
    }

    double elapsed_ms = 1000.0 * (double)(clock() - t0) / CLOCKS_PER_SEC;

    if (jf) {
        fprintf(jf, "  ],\n");
        fprintf(jf, "  \"summary\": {\n");
        fprintf(jf, "    \"products\": %d, \"orders\": %d, \"skipped_orders\": %d,\n",
                pcount, ocount, skipped);
        fprintf(jf, "    \"max_weight_kg\": %.1f, \"max_volume_l\": %.1f,\n",
                limit.max_weight_kg, limit.max_volume_l);
        fprintf(jf, "    \"single_runs\": %d, \"single_stops\": %d, \"single_dist_m\": %.1f, \"single_time_min\": %.2f,\n",
                ocount, single_stops, single_dist, single_time);
        fprintf(jf, "    \"batch_runs\": %d, \"batch_stops\": %d,\n", bcount, batch_stops);
        fprintf(jf, "    \"nn_dist_m\": %.1f, \"nn_time_min\": %.2f, \"nn_dist_saved_pct\": %.1f,\n",
                nn_dist, nn_time, 100.0 * (single_dist - nn_dist) / single_dist);
        fprintf(jf, "    \"sav_dist_m\": %.1f, \"sav_time_min\": %.2f, \"sav_dist_saved_pct\": %.1f,\n",
                sav_dist, sav_time, 100.0 * (single_dist - sav_dist) / single_dist);
        fprintf(jf, "    \"runtime_ms\": %.2f\n", elapsed_ms);
        fprintf(jf, "  }\n}\n");
        fclose(jf);
    }

    printf("Warehouse Order Picking Optimizer (ISO C11)\n");
    printf("Loaded %d products and %d orders (skipped %d oversized)\n", pcount, ocount, skipped);
    printf("Picker Constraints: %.1f kg | %.1f L\n", limit.max_weight_kg, limit.max_volume_l);
    printf("--------------------------------------------------------------------------\n");
    printf("Single-Order Picking      : %4d runs | %4d stops | %8.1f m | %6.2f min\n",
           ocount, single_stops, single_dist, single_time);
    printf("Batched (Nearest-Neighbor): %4d runs | %4d stops | %8.1f m | %6.2f min | Saved: %.1f%%\n",
           bcount, batch_stops, nn_dist, nn_time, 100.0 * (single_dist - nn_dist) / single_dist);
    printf("Batched (Savings)         : %4d runs | %4d stops | %8.1f m | %6.2f min | Saved: %.1f%%\n",
           bcount, batch_stops, sav_dist, sav_time, 100.0 * (single_dist - sav_dist) / single_dist);
    printf("--------------------------------------------------------------------------\n");
    printf("Total C11 Runtime: %.2f ms | JSON exported to %s\n", elapsed_ms, json_out);

    for (int b = 0; b < bcount; b++) free(batches[b].order_ids);
    free(batches);
    for (int i = 0; i < ocount; i++) free(orders[i].items);
    free(orders);
    free(catalog);
    return 0;
}
