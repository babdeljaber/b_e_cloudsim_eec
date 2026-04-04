//
//  Scheduler_alt.cpp
//  CloudSim
//
//  Created by ELMOOTAZBELLAH ELNOZAHY on 10/20/24.
//

// based on paper

#include "Scheduler.hpp"
#include <algorithm>
#include <string>
#include <unordered_set>
#include <unordered_map>

extern bool VM_IsPendingMigration(VMId_t vm_id);

static bool migrating = false;
static unsigned active_machines = 16;


struct VMUtilEntry {

    VMId_t id;
    double vmUtilPercent;

    bool operator>(const VMUtilEntry& other) const {
        return vmUtilPercent > other.vmUtilPercent;
    }
    
};

// Sort tasks by earliest deadline first instead of memory, tiebreakers with SLA, then less memory, then id.
struct TaskMemoryEntry {
    TaskId_t id;
    unsigned memory;
    Time_t target_completion;
    SLAType_t required_sla;

    bool operator<(const TaskMemoryEntry& o) const {
        if (target_completion != o.target_completion) return target_completion < o.target_completion;
        if (required_sla != o.required_sla) return required_sla < o.required_sla;
        if (memory != o.memory) return memory < o.memory;
        return id < o.id;
    }
};


std::vector<TaskMemoryEntry> task_queue;
std::vector<VMUtilEntry> vm_queue;
std::vector<MachineId_t> sleeping;
std::unordered_set<MachineId_t> vms_migrate_wip; // VMs that are currently involved in a migratiion, but MigrationDone not called yet, to prevent ping ponging
std::unordered_map<MachineId_t, VMId_t> vms_prev_host; // VMs mapped to their source machine they last migrated from
std::unordered_map<MachineId_t, VMId_t> vms_to_migrate; // VMs that are pending to be migrated, mapped to their target machine
std::unordered_map<VMId_t, Time_t> vms_migration_cooldown; // VMs mapped to the time they can be migrated again
Time_t last_low_thresh_migrate = 0;

const double upper_thresh = 0.80;
const double lower_thresh = 0.20;
const Time_t MigrationCooldown = 10000000; //Wait 10 seconds if VM is moving back to previous host to prevent thrashing
const double MaxUtilAfterMigration = 0.68; //Don't migrate to a machine if it would cause the machine to be above this utilization to prevent thrashing
const unsigned MemoryBuffer = 24; //Allow headroom for overhead of migration and other small tasks to prevent thrashing and failing checks and overflows
const unsigned TooManySLA0Tasks = 16; //If there are more than this number of high SLA tasks waiting, wait to consolidate

void Scheduler::Init() {
    // Find the parameters of the clusters
    // Get the total number of machines
    // For each machine:
    //      Get the type of the machine
    //      Get the memory of the machine
    //      Get the number of CPUs
    //      Get if there is a GPU or not
    // 
    
    
    active_machines = Machine_GetTotal();
    SimOutput("Scheduler::Init(): Total number of machines is " + to_string(Machine_GetTotal()), 3);
    SimOutput("Scheduler::Init(): Initializing scheduler", 1);

    //Make sure to clear and clean up the machines and vms before
    //initializing them to prevent stale data from previous runs
    machines.clear();
    vms.clear();
    task_queue.clear();
    vm_queue.clear();
    sleeping.clear();
    vms_to_migrate.clear();

    // Clear the Anti Ping Pong state to prevent any stale data 
    // from previous runs that might prevent migrations in the beginning of the simulation
    vms_prev_host.clear();
    vms_migration_cooldown.clear();
    vms_migrate_wip.clear();
    last_low_thresh_migrate = 0;

    // for(unsigned i = 0; i < active_machines; i++)
    //     vms.push_back(VM_Create(LINUX, X86));

    for(unsigned i = 0; i < active_machines; i++) {
        // Getting a machine
        // Get that machine's info for the parameters
        MachineId_t machine_id = MachineId_t(i);
        machines.push_back(machine_id);

        // MachineInfo_t info = Machine_GetInfo(machine_id);
        // vms[i] = VM_Create(info.type, info.cpu);
    }    
    
    // for(unsigned i = 0; i < active_machines; i++) {
    //     VM_Attach(vms[i], machines[i]);
    // }

    // Setting the core performances for machine 0 as an example
    // bool dynamic = false;
    // if(dynamic)
    //     for(unsigned i = 0; i<4 ; i++)
    //         for(unsigned j = 0; j < 8; j++)
    //             Machine_SetCorePerformance(MachineId_t(0), j, P3);
    // Turn off the ARM machines
    // for(unsigned i = 24; i < Machine_GetTotal(); i++)
    //     Machine_SetState(MachineId_t(i), S5);

    // if(vms.size() != 0) {
    //     SimOutput("Scheduler::Init(): VM ids are " + to_string(vms[0]) + " ahd " + to_string(vms[1]), 3);
    // }
}


void Scheduler::MigrationComplete(Time_t time, VMId_t vm_id) {
    // Update your data structure. The VM now can receive new tasks
    vms_migrate_wip.erase(vm_id); // Remove the VM from the set of VMs in the process of migrating
}

// helper to check if a VM is ready to receive a task
bool Scheduler::vm_ready_for_task(VMId_t vm_id) {
    // If it's pending migration or there are VMs currently in process of migrating
    if (VM_IsPendingMigration(vm_id) || vms_migrate_wip.count(vm_id) != 0) {
        return false;
    }
    return true;
}

// helper to find best machine to place a task on
static MachineId_t choose_best_machine(const std::vector<MachineId_t>& machines, const std::unordered_set<MachineId_t>& sleeping, CPUType_t cpu_type, unsigned memory, bool gpu_capable, SLAType_t sla_type) {
    if (sla_type == SLA0) {
        // For high SLA tasks, prioritize machines with higher MIPs and the required CPU type
        MachineId_t best_machine = 0xFFFFFFFF;
        unsigned best_mips = 0;
        double best_util_after = 2.0;

        // Iterate through machines to find best one
        for (int i = 0; i < machines.size(); i++) {
            MachineInfo_t machine_info = Machine_GetInfo(machines[i]);
            if (machine_info.cpu != cpu_type || machine_info.s_state != S0 || machine_info.memory_used + memory + VM_MEMORY_OVERHEAD + MemoryBuffer > machine_info.memory_size) {
                // CPU type doesnt match or machine is asleep or machine is overcommitted, skip
                continue;
            }
            unsigned mips = machine_info.performance.empty() ? 0 : (unsigned) machine_info.performance[0];
            unsigned curr_mem_usage = machine_info.memory_used + memory + VM_MEMORY_OVERHEAD + MemoryBuffer;
            double util_after = (double) curr_mem_usage / machine_info.memory_size;

            // Prioritize machines with higher MIPS, 
            // but if MIPS are the same, prefer the one that would have 
            // lower utilization after placing the task to prevent thrashing
            if (mips > best_mips || (mips == best_mips && util_after < best_util_after)) {
                best_mips = mips;
                best_util_after = util_after;
                best_machine = machine_info.machine_id;
            }
        }
        return best_machine;
    } 

    // All other SLA types here
    MachineId_t best_machine = 0xFFFFFFFF;
    double min_increase = 0xFFFFFFFF;
    unsigned best_mips = 0;
    for (int i = 0; i < machines.size(); i++) {
        MachineInfo_t machine_info = Machine_GetInfo(machines[i]);
        if (machine_info.cpu != cpu_type || machine_info.s_state != S0 
            || machine_info.memory_used + memory + VM_MEMORY_OVERHEAD + MemoryBuffer > machine_info.memory_size || sleeping.count(machines[i]) != 0) {
            // Incompatible CPU type or machine is asleep or machine is overcommitted, skip
            continue;
        }

        double increase = ((memory + VM_MEMORY_OVERHEAD + MemoryBuffer + machine_info.memory_used) / machine_info.memory_size) - (machine_info.memory_used / machine_info.memory_size);
        if (gpu_capable && machine_info.gpus) {
            increase -= 0.01; // Prefer machines with GPUs for GPU capable tasks by artificially reducing their increase to utilization
        }

        unsigned mips = machine_info.performance.empty() ? 0 : machine_info.performance[0];

        // Prioritize machines with least increase in utilization to prevent thrashing, but if increase is the same, prefer the one with higher MIPS
        if (increase < min_increase) {
            min_increase = increase;
            best_machine = machines[i];
            best_mips = mips;
        } else if (increase - min_increase < 0.001 && mips > best_mips) { 
            // If increase is the same (within a small threshold), prefer higher MIPS 
            best_machine = machine_info.machine_id;
            best_mips = mips;
        }
    }
    return best_machine;
    
}

void Scheduler::NewTask(Time_t now, TaskId_t task_id) {
    // Get the task parameters
    bool GPU_Capable = IsTaskGPUCapable(task_id);
    unsigned memory = GetTaskMemory(task_id);
    VMType_t vm_type = RequiredVMType(task_id);
    SLAType_t sla_type = RequiredSLA(task_id);
    CPUType_t cpu_type = RequiredCPUType(task_id);

    
    // Decide to attach the task to an existing VM, 
    //      vm.AddTask(taskid, Priority_T priority); or
    // Create a new VM, attach the VM to a machine
    //      VM vm(type of the VM)
    //      vm.Attach(machine_id);
    //      vm.AddTask(taskid, Priority_t priority) or
    // Turn on a machine, create a new VM, attach it to the VM, then add the task
    //
    // Turn on a machine, migrate an existing VM from a loaded machine....
    //
    // Other possibilities as desired

    //We weren't getting the SLA requirements for each task before.
    //Therefore, assign the higher SLA tasks to higher priority.
    if(sla_type == SLA0) {
        SetTaskPriority(task_id, HIGH_PRIORITY);
    }
    else if(sla_type == SLA1) {
        SetTaskPriority(task_id, MID_PRIORITY);
    }
    else {
        SetTaskPriority(task_id, LOW_PRIORITY);
    }

    // unsigned highest_leftover_mem = -1;
    int best_vm = -1; //placeholder
    int best_vm_mips = -1; 
    //First look for best VM to put task in
    for (int i = 0; i < vm_queue.size(); i++) {
        VMId_t vm_id = vm_queue[i].id;
        if (!vm_ready_for_task(vm_id)) {
            //VM is migrating or in process of being migrated, or in cooldown period after migration, so skip it
            continue;
        }

        //Get the VMs info
        VMInfo_t vm_info = VM_GetInfo(vm_queue[i].id);

        //Look at machine's info. 
        MachineInfo_t machine_info = Machine_GetInfo(VM_GetInfo(vm_queue[i].id).machine_id);

        //Check compatibility between CPU and VM type
        if (vm_info.cpu != cpu_type || vm_info.vm_type != vm_type || sleeping.count(machine_info.machine_id) != 0
        || machine_info.s_state != S0 || machine_info.memory_used + MemoryBuffer > machine_info.memory_size) {
            //If it's not compatible, or if the machine is sleeping or overcommitted, skip it
            continue;
        }
        
        int mips = machine_info.performance.empty() ? 0 : (int) machine_info.performance[0]; //Grab the machine performance
        if (mips > best_vm_mips || best_vm == -1) {
            //If the machine has better performance than the best we've seen, it's the new best VM, prefer that machine
            best_vm_mips = mips;
            best_vm = i;
        }
        
    }

    if (best_vm != -1) {
        //There was a VM deemed compatible, thus add the task to that VM
        VMId_t chosen_vm = vm_queue[best_vm].id;
        VM_AddTask(chosen_vm, task_id, (Priority_t) GetTaskPriority(task_id));
        
        MachineInfo_t machine_info = Machine_GetInfo(VM_GetInfo(chosen_vm).machine_id);
        double update = machine_info.memory_used / machine_info.memory_size;
        updateUtil(update, machine_info.machine_id);
        std::sort(vm_queue.begin(), vm_queue.end(), std:: greater<VMUtilEntry>());
        return;
    }

    //Otherwise, there's no compatible VM. Create one on machine that is least loaded
    // highest_leftover_mem = -1;
    MachineId_t best_machine = choose_best_machine(machines, sleeping, cpu_type, memory, GPU_Capable, sla_type); //placeholder

    //There was a best machine that was found
    if (best_machine != 0xFFFFFFFF) {
        //Create the VM on this machine
        MachineInfo_t machine_info = Machine_GetInfo(best_machine);
        VMId_t new_vm = VM_Create(vm_type, cpu_type);
        vms.push_back(new_vm); //Add VM to list of VMs

        VM_Attach(new_vm, best_machine);

        //Add the task to the newly attached VM
        VM_AddTask(new_vm, task_id, (Priority_t) GetTaskPriority(task_id));
        double update = machine_info.memory_used/machine_info.memory_size;
        vm_queue.push_back({new_vm, update});
        updateUtil(update, best_machine);
        std::sort(vm_queue.begin(), vm_queue.end(), std:: greater<VMUtilEntry>());
        return;
    }
    

    //If we reach this point, nothing is available, so we have to queue the task
    TaskInfo_t task_info = GetTaskInfo(task_id);
    task_queue.push_back({task_id, memory, task_info.target_completion, task_info.required_sla});
    std::sort(task_queue.begin(), task_queue.end());
}

// helper for recalculating machine utilization
void Scheduler::updateUtil(double update, MachineId_t id) {
    for (int i = 0; i < vm_queue.size(); i++){
        VMInfo_t vm = VM_GetInfo(vm_queue[i].id);
        if (vm.machine_id == id) {
            vm_queue[i].vmUtilPercent = update;
        }
    }
}

void BoostBusyHosts(const std::vector<MachineId_t>& machines, 
    const std::unordered_set<MachineId_t>& sleeping) {
    for (MachineId_t machine_id : machines) {
        if (sleeping.count(machine_id) != 0 ) {
            // Machine is not sleeping, boost it to P0 to try to finish tasks faster and meet SLAs
            continue;
        }

        MachineInfo_t machine_info = Machine_GetInfo(machine_id);
        if (machine_info.s_state != S0 || machine_info.active_vms == 0) {
            continue; // Skip machines that are asleep or have no VMs
        }
        for (unsigned c = 0; c < machine_info.num_cpus; ++c) {
            Machine_SetCorePerformance(machine_id, c, P0);
        }
    }
}

// Helper function to see if migration was started 
bool TryMigrate(VMId_t vm_id, MachineId_t dest, Time_t now) {
    if (VM_IsPendingMigration(vm_id) || vms_migrate_wip.count(vm_id) != 0) {
        // VM is already pending migration or in process of being migrated, so skip it
        return false;
    }

    VMInfo_t vm_info = VM_GetInfo(vm_id);
    MachineId_t source_host = vm_info.machine_id;
    if (source_host == dest) {
        return false; // Don't try to migrate to the same place
    }
    vms_migrate_wip.insert(vm_id); // Mark the VM as in the process of migrating to prevent ping ponging
    try {
        // Might fail
        VM_Migrate(vm_id, dest);
    } catch (... /*any exceptions*/) {
        vms_migrate_wip.erase(vm_id); // Remove the VM from the set of VMs in the process of migrating
        throw;
    }

    vms_prev_host[vm_id] = source_host; // Update the last host this VM migrated from for anti-ping pong purposes
    vms_migration_cooldown[vm_id] = now + MigrationCooldown; // Set the cooldown time for this VM to prevent thrashing
    return true; // The migration successfully started
}

bool HighIncompleteSLA0Tasks() {
    unsigned num_tasks = GetNumTasks();
    unsigned num_incomplete = 0;
    //Iterate through the tasks to count how many incomplete SLA0 tasks there are 
    for (int i = 0; i < num_tasks; ++i) {
        TaskId_t task_id = (TaskId_t) i;
        if (IsTaskCompleted(task_id)) {
            continue; // Skip completed tasks
        }
        if (GetTaskInfo(task_id).required_sla == SLA0) {
            num_incomplete++; // Count the number of incomplete SLA0 tasks
        }
        
    }
    return num_incomplete >= TooManySLA0Tasks;
}

static bool AnyIncompleteTasks() {
    unsigned num_tasks = GetNumTasks();
    for (int i = 0; i < num_tasks; i++) {
        if (!IsTaskCompleted((TaskId_t) i)) {
            return true; // There is at least one incomplete task
        }
    }
    return false;
}

void Scheduler::PeriodicCheck(Time_t now) {
    // This method should be called from SchedulerCheck()
    // SchedulerCheck is called periodically by the simulator to allow you to monitor, make decisions, adjustments, etc.
    // Unlike the other invocations of the scheduler, this one doesn't report any specific event
    // Recommendation: Take advantage of this function to do some monitoring and adjustments as necessary

    //Boost hosts that are busy to P0 to try to finish tasks faster and meet SLAs, and put idle hosts to sleep
    BoostBusyHosts(machines, sleeping);

    int tasks_drained = 0;
    int drain_limit = 100000; //Limit the number of tasks we try to drain in one check to prevent infinite loops

    while (task_queue.size() > 0 && tasks_drained < drain_limit) {
        ++tasks_drained;

        // Sort tasks by earliest deadline first instead of memory, 
        // tiebreakers with SLA, then less memory, then id to try to meet SLAs better
        std::sort(task_queue.begin(), task_queue.end());

        bool placed = false; // track if we placed any task on outer while iteration
        for (int rotate = 0; rotate < task_queue.size(); ++rotate) {
            // Get task info
            TaskId_t task_id = task_queue[0].id;
            unsigned memory = GetTaskMemory(task_id);
            VMType_t vm_type = RequiredVMType(task_id);
            SLAType_t sla_type = RequiredSLA(task_id);
            CPUType_t cpu_type = RequiredCPUType(task_id);
            bool GPU_Capable = IsTaskGPUCapable(task_id);

            // Assign SLA and priority
            if(sla_type == SLA0) {
            SetTaskPriority(task_id, HIGH_PRIORITY);
            }
            else if(sla_type == SLA1) {
                SetTaskPriority(task_id, MID_PRIORITY);
            }
            else {
                SetTaskPriority(task_id, LOW_PRIORITY);
            }

            // VM PORTION!
            // unsigned highest_leftover_mem = -1;
            int best_vm = -1; //placeholder
            int best_vm_mips = -1; 
            //First look for best VM to put task in
            for (int i = 0; i < vm_queue.size(); i++) {
                VMId_t vm_id = vm_queue[i].id;
                if (!vm_ready_for_task(vm_id)) {
                    //VM is migrating or in process of being migrated, or in cooldown period after migration, so skip it
                    continue;
                }

                //Get the VMs info
                VMInfo_t vm_info = VM_GetInfo(vm_queue[i].id);

                //Look at machine's info. 
                MachineInfo_t machine_info = Machine_GetInfo(VM_GetInfo(vm_queue[i].id).machine_id);

                //Check compatibility between CPU and VM type
                if (vm_info.cpu != cpu_type || vm_info.vm_type != vm_type || sleeping.count(machine_info.machine_id) != 0
                || machine_info.s_state != S0 || machine_info.memory_used + MemoryBuffer > machine_info.memory_size) {
                    //If it's not compatible, or if the machine is sleeping or overcommitted, skip it
                    continue;
                }
                
                int mips = machine_info.performance.empty() ? 0 : (int) machine_info.performance[0]; //Grab the machine performance
                if (mips > best_vm_mips || best_vm == -1) {
                    //If the machine has better performance than the best we've seen, it's the new best VM, prefer that machine
                    best_vm_mips = mips;
                    best_vm = i;
                }
                
            }

            if (best_vm != -1) {
                //There was a VM deemed compatible, thus add the task to that VM
                VMId_t chosen_vm = vm_queue[best_vm].id;
                VM_AddTask(chosen_vm, task_id, (Priority_t) GetTaskPriority(task_id));
                
                MachineInfo_t machine_info = Machine_GetInfo(VM_GetInfo(chosen_vm).machine_id);
                double update = machine_info.memory_used / machine_info.memory_size;
                updateUtil(update, machine_info.machine_id);
                std::sort(vm_queue.begin(), vm_queue.end(), std:: greater<VMUtilEntry>());


                //New! Remove task from the wait queue
                task_queue.erase(task_queue.begin());
                placed = true;
                //No need to rotate anymore since we placed a task.
                break;
            }

            MachineId_t best_machine = choose_best_machine(machines, sleeping, cpu_type, memory, GPU_Capable, sla_type); //placeholder

            //There was a best machine that was found
            if (best_machine != 0xFFFFFFFF) {
                //Create the VM on this machine
                MachineInfo_t machine_info = Machine_GetInfo(best_machine);
                VMId_t new_vm = VM_Create(vm_type, cpu_type);
                vms.push_back(new_vm); //Add VM to list of VMs

                VM_Attach(new_vm, best_machine);

                //Add the task to the newly attached VM
                VM_AddTask(new_vm, task_id, (Priority_t) GetTaskPriority(task_id));
                double update = machine_info.memory_used/machine_info.memory_size;
                vm_queue.push_back({new_vm, update});
                updateUtil(update, best_machine);
                std::sort(vm_queue.begin(), vm_queue.end(), std:: greater<VMUtilEntry>());
                task_queue.erase(task_queue.begin());
                placed = true;
                break;
            }

            //If we reached this part of the loop, we never break, meaning we weren't able to place the task
            //Rotate the queue to try the next task in line if we weren't able to place this one
            std::rotate(task_queue.begin(), task_queue.begin() + 1, task_queue.end()); 
        }

        //If we were able to place a task, try to place another one before we consider waking up machines or migrating VMs
        if (placed) continue;
       
        //Made it here, now we consider waking machines

        TaskId_t wakeup_task = task_queue[0].id; //Use this task to decide who to wake
        unsigned wakeup_memory = GetTaskMemory(wakeup_task);
        CPUType_t wakeup_cpu = RequiredCPUType(wakeup_task);

        // Look for a sleeping machine that the task can go on once powered on
        for (int i = 0; i < machines.size(); i++) {
            MachineInfo_t machine_info = Machine_GetInfo(machines[i]);
            if (machine_info.cpu != wakeup_cpu || machine_info.s_state == S0 || machine_info.memory_used + wakeup_memory + VM_MEMORY_OVERHEAD + MemoryBuffer > machine_info.memory_size) {
                continue;
            }
            // Wake up the machine, and let the task be scheduled in the next iteration of the loop
            Machine_SetState(machines[i], S0);
            break;
        }

        //Already attempted a wake, so stop draining until next PeriodicCheck
        break;
    }

    // We need to check to see if we alreayd started a migration in this PeriodicCheck
    bool migrated = false;
        
    // Need to finish migrations that were waiting for a machine to finish waking up 
    for (std::unordered_map<MachineId_t, VMId_t>::iterator pending_wake = vms_to_migrate.begin(); pending_wake != vms_to_migrate.end() && !migrated;) {
        MachineId_t machine_id = pending_wake->first; //The machine we woke up and want to migrate onto
        VMId_t vm_id = pending_wake->second; //The VM we want to migrate

        //Check our records to see if this host is still sleeping, if it is skip until it is awake
        if (sleeping.count(machine_id) != 0) {
            ++pending_wake; // Look for the next pair that is looking to migrate
            continue; // Try again later, machine still asleep
        }

        //If we made it here, the machine is awake and we can migrate the VM to it
        MachineInfo_t machine_info = Machine_GetInfo(machine_id);
        if(machine_info.s_state != S0 || VM_IsPendingMigration(vm_id)) {
            // Another extra check to ensure we are not migrating to a sleeping machine
            // Machine is not actually ready to receive the VM, skip for now and try again in the next PeriodicCheck
            ++pending_wake; // Look for the next pair that is looking to migrate
            continue;
        }

        
        //Try migrating now
        if (TryMigrate(vm_id, machine_id, now)) {
            pending_wake = vms_to_migrate.erase(pending_wake); // Remove from the list of VMs waiting to be migrated since we successfully started the migration
            migrated = true; // We started a migration, so we should wait until the next Period
        } else {
            //Migration failed, likely due to machine still not being fully awake or some transient condition, try again in the next PeriodicCheck
            ++pending_wake; // Look for the next pair that is looking to migrate
        }

    }

    //Have the machines react to their memory utilization whether it is high or low
    for (int i = 0; i < machines.size(); i++) {
        //Get the current machine's utilization
        MachineInfo_t machine_info = Machine_GetInfo(machines[i]);
        double util = machine_info.memory_used / machine_info.memory_size;

        //Underloaded, try to migrate and consolidate or power down if empty
        if (util < lower_thresh) {
            //Only allow one low utilization migrate per gap
            //Can migrate if there aren't too many incomplete SLA0 tasks, and the task queue is empty, 
            //and either there hasn't been a low threshold migration in a while 
            //or the cooldown for migration has past 
            const bool can_migrate = !HighIncompleteSLA0Tasks() && task_queue.empty() 
                && (last_low_thresh_migrate == 0 || now - last_low_thresh_migrate >= MigrationCooldown);
            
            if (can_migrate) {
                for (int j = 0; j < vm_queue.size(); j++){
                    VMInfo_t vm_info = VM_GetInfo(vm_queue[j].id);
                    if (vm_info.machine_id != machines[i]) {
                        continue; //Ignore VMs that are attached to other hosts
                    }

                    //Pick a valid destination
                    MachineId_t dest = 0xFFFFFFFF;
                    dest = findMachine(vm_queue[j].id, vm_info, machines[i], now);
                    if (dest == 0xFFFFFFFF) {
                        continue; //No valid destination found, skip this VM for migration
                    }

                    //Start the migration so long as the simulator is okay with it
                    if (TryMigrate(vm_queue[j].id, dest, now)) {
                        //We migrated. Yay
                        migrated = true;
                        last_low_thresh_migrate = now; //Update the last migration time to prevent thrashing
                        break;
                    }
                }
            }

            if (!migrated) {
                //Refresh the host info
                machine_info = Machine_GetInfo(machines[i]);
                if (machine_info.active_vms == 0 && task_queue.empty() && !AnyIncompleteTasks()) {
                    //If we weren't able to migrate any VMs but the machine is actually empty, put it to sleep
                    Machine_SetState(machines[i], S5);
                    sleeping.insert(machines[i]);
                }
            }
        } else if (util > upper_thresh) {
            // Look for the attached VMs
            for (int j = 0; j < vm_queue.size(); j++){
                VMInfo_t vm_info = VM_GetInfo(vm_queue[j].id);
                if (vm_info.machine_id != machines[i]) {
                    continue; //Ignore VMs that are attached to other hosts
                }

                //Refresh the machine info to get the most up to date utilization after each migration attempt
                machine_info = Machine_GetInfo(machines[i]);
                util = (double) machine_info.memory_used / (double) machine_info.memory_size;
                if (util <= upper_thresh) {
                    break; // If the machine is no longer above the upper threshold, stop trying to migrate more VMs off of it
                }

                //Pick a valid destination
                MachineId_t dest = findMachine(vm_queue[j].id, vm_info, machines[i], now);
                if (dest != 0xFFFFFFFF) {
                    if(TryMigrate(vm_queue[j].id, dest, now)) {
                        migrated = true;
                        break; // We successfully started a migration, 
                        //break to refresh machine info and utilization before trying to migrate another VM off the same host to prevent thrashing
                    }
                } else {
                    //No valid destination found for this VM, look at sleeping host ids to try waking one
                    std::vector<MachineId_t> sleep_list(sleeping.begin(), sleeping.end());
                    for (int k = 0; k < sleep_list.size(); k++) {
                        MachineId_t potential_dest = sleep_list[k];
                        if (vms_to_migrate.count(potential_dest) != 0) {
                            continue; // This machine is already waiting for a VM to migrate to it once it wakes up, skip it
                        }
                    
                        MachineInfo_t potential_info = Machine_GetInfo(potential_dest);
                        if (potential_info.cpu != vm_info.cpu) {
                            continue; // Machine is not actually a valid destination, skip it
                        }

                        //Put VM onto machine once it finishes waking up
                        vms_to_migrate[potential_dest] = vm_queue[j].id; // Record that we want to migrate this VM to this machine once it wakes up
                        sleeping.erase(potential_dest); // Remove from sleeping set since we are waking it up
                        Machine_SetState(potential_dest, S0); // Wake up the machine

                        // Stop trying to place tasks or migrate other VMs 
                        //in this PeriodicCheck since we need to wait for this 
                        //machine to wake up and the migration to start in the next PeriodicCheck to prevent thrashing
                        return;
                    }
                }
            }
        }
    }
}

void Scheduler::OnMachineReady(Time_t time, MachineId_t machine_id) {
    // This function is called when a machine finishes waking up and is ready to receive tasks and VMs
    
    sleeping.erase(machine_id); // Remove from sleeping set since it's now awake
    auto pending_wake = vms_to_migrate.find(machine_id); // Get the current list of VMs waiting to be migrated to a machine that just woke up
    if (pending_wake != vms_to_migrate.end()) {
        // There is a VM waiting to be migrated to this machine, try to migrate it now that the machine is awake
        VMId_t vm_id = pending_wake->second;
        if (!VM_IsPendingMigration(vm_id)) {
            // VM is not already pending migration or in the process of being migrated, so we can try to migrate it now
            if (TryMigrate(vm_id, machine_id, time)) {
                vms_to_migrate.erase(pending_wake); // Remove from the list of VMs waiting to be migrated since we just started the migration
            }
        }
    }
}

void Scheduler::RelieveMemPressure(Time_t time, MachineId_t machine_id) {
    if (sleeping.count(machine_id) != 0) {
        return; // Machine is already sleeping, no need to do anything
    }
    MachineInfo_t machine_info = Machine_GetInfo(machine_id);
    if (machine_info.s_state != S0) {
        return; // Machine is not in a state to be put to sleep, so skip it
    }
    
    for (int i = 0; i < vm_queue.size(); ++i){
        VMId_t vm_id = vm_queue[i].id;
        VMInfo_t vm_info = VM_GetInfo(vm_id);
        if (vm_info.machine_id != machine_id) {
            continue; //Ignore VMs that are attached to other hosts
        }

        if (!vm_ready_for_task(vm_id)) {
            continue; // VM is migrating or in process of being migrated, or in cooldown period after migration, so skip it
        }

        MachineId_t dest = 0xFFFFFFFF;
        dest = findMachine(vm_id, vm_info, machine_id, time);
        if (dest != 0xFFFFFFFF) {
            continue;
        }
        TryMigrate(vm_id, dest, time);
        return;
    }
}

MachineId_t Scheduler::findMachine(VMId_t vm_id, VMInfo_t vm_info, MachineId_t source, Time_t now){
    // calculate total memory usage by vm
    unsigned total_mem = 0;
    bool needsGPU = false;
    for(int i = 0; i < vm_info.active_tasks.size(); i++) {
        TaskInfo_t task_info = GetTaskInfo(vm_info.active_tasks[i]);
        total_mem += task_info.required_memory;
        if (task_info.gpu_capable) needsGPU = true;
    }
    
    //Track the best machine and lowest migration score
    MachineId_t best_machine = 0xFFFFFFFF;
    double best_util_after = 0xFFFFFFFF;
    for (int i = 0; i < machines.size(); i++){
        // if (machines[i] == m) continue;

        MachineId_t machine_id = machines[i];
        if (machine_id == source) continue; // Don't try to migrate to the same machine

        //Safeguard against ping-ponging
        //Don't send VM straight back to host it just left until the cooldown period has passed
        if (vms_prev_host.count(vm_id) != 0 && vms_migration_cooldown.count(vm_id) != 0 && machine_id == vms_prev_host[vm_id] && now < vms_migration_cooldown[vm_id]) {
            continue; //Skip the destination until cooldown over
        }

        if(sleeping.count(machine_id) != 0) {
            continue; //Host is sleeping, skip it!
        }

        //Look at the candidate
        MachineInfo_t machine_info = Machine_GetInfo(machines[i]);
        if (machine_info.cpu != vm_info.cpu || machine_info.s_state != S0) {
            continue; // Not compatible
        }

        unsigned mem_after = machine_info.memory_used + total_mem + VM_MEMORY_OVERHEAD + MemoryBuffer;
        if (mem_after > machine_info.memory_size) {
            continue; // Machine would be overcommitted, skip it
        }

        double util_after = (double) mem_after / (double) machine_info.memory_size;
        if (util_after > MaxUtilAfterMigration) {
            continue; // Don't migrate if it would lead to very high utilization
        }

        //Get the higest mips
        unsigned mips = machine_info.performance.empty() ? 0 : (unsigned) machine_info.performance[0];
        double score = util_after - 1e-6 * (double) mips; // Prefer machines with lower utilization after migration, but break ties with higher MIPS
        if (needsGPU && !machine_info.gpus) {
            score -= 0.01; // Give extra preference for GPU machines in tie breaker cases
        }

        if (score < best_util_after) {
            best_util_after = score;
            best_machine = machine_id;
        }
    }
    return best_machine;
}

void Scheduler::Shutdown(Time_t time) {
    // Do your final reporting and bookkeeping here.
    // Report about the total energy consumed
    // Report about the SLA compliance
    // Shutdown everything to be tidy :-)
    for(auto & vm: vms) {
        VM_Shutdown(vm);
    }
    SimOutput("SimulationComplete(): Finished!", 4);
    SimOutput("SimulationComplete(): Time is " + to_string(time), 4);
}

void Scheduler::TaskComplete(Time_t now, TaskId_t task_id) {
    // Do any bookkeeping necessary for the data structures
    // Decide if a machine is to be turned off, slowed down, or VMs to be migrated according to your policy
    // This is an opportunity to make any adjustments to optimize performance/energy
    SimOutput("Scheduler::TaskComplete(): Task " + to_string(task_id) + " is complete at " + to_string(now), 4);
}

// Public interface below

static Scheduler Scheduler;

void InitScheduler() {
    SimOutput("InitScheduler(): Initializing scheduler", 4);
    Scheduler.Init();
}

void HandleNewTask(Time_t time, TaskId_t task_id) {
    SimOutput("HandleNewTask(): Received new task " + to_string(task_id) + " at time " + to_string(time), 4);
    Scheduler.NewTask(time, task_id);
}

void HandleTaskCompletion(Time_t time, TaskId_t task_id) {
    SimOutput("HandleTaskCompletion(): Task " + to_string(task_id) + " completed at time " + to_string(time), 4);
    Scheduler.TaskComplete(time, task_id);
}

void MemoryWarning(Time_t time, MachineId_t machine_id) {
    // The simulator is alerting you that machine identified by machine_id is overcommitted
    SimOutput("MemoryWarning(): Overflow at " + to_string(machine_id) + " was detected at time " + to_string(time), 0);

    //Keep track of last relief attempt on every host so it doesn't give many warnings in a row and thrash
    static std::unordered_map<MachineId_t, Time_t> last_relief_time;
    Time_t &last = last_relief_time[machine_id];
    const unsigned MemoryWarningCooldown = 400000; // Don't attempt relief more than once every 400000 seconds for the same machine to prevent thrashing
    if (last != 0 && time - last < MemoryWarningCooldown) {
        return; // Don't attempt relief too frequently
    }
    last = time;
    Scheduler.RelieveMemPressure(time, machine_id);
}

void MigrationDone(Time_t time, VMId_t vm_id) {
    // The function is called on to alert you that migration is complete
    SimOutput("MigrationDone(): Migration of VM " + to_string(vm_id) + " was completed at time " + to_string(time), 4);
    Scheduler.MigrationComplete(time, vm_id);
    migrating = false;
}

void SchedulerCheck(Time_t time) {
    // This function is called periodically by the simulator, no specific event
    SimOutput("SchedulerCheck(): SchedulerCheck() called at " + to_string(time), 4);
    Scheduler.PeriodicCheck(time);
    // static unsigned counts = 0;
    // counts++;
    // if(counts == 10) {
    //     migrating = true;
    //     VM_Migrate(1, 9);
    // }
}

void SimulationComplete(Time_t time) {
    // This function is called before the simulation terminates Add whatever you feel like.
    cout << "SLA violation report" << endl;
    cout << "SLA0: " << GetSLAReport(SLA0) << "%" << endl;
    cout << "SLA1: " << GetSLAReport(SLA1) << "%" << endl;
    cout << "SLA2: " << GetSLAReport(SLA2) << "%" << endl;     // SLA3 do not have SLA violation issues
    cout << "Total Energy " << Machine_GetClusterEnergy() << "KW-Hour" << endl;
    cout << "Simulation run finished in " << double(time)/1000000 << " seconds" << endl;
    SimOutput("SimulationComplete(): Simulation finished at time " + to_string(time), 4);
    
    Scheduler.Shutdown(time);
}

void SLAWarning(Time_t time, TaskId_t task_id) {
    
}

void StateChangeComplete(Time_t time, MachineId_t machine_id) {
    // Called in response to an earlier request to change the state of a machine
    Scheduler.OnMachineReady(time, machine_id);
}

